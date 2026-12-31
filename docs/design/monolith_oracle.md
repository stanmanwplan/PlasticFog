# The monolith oracle and the agreement protocol (pass AG2c)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

What `pf_App --dry-run --deep --monolith <out.zpl>` writes, what
`tests/e2e/run_document.sh --agree` proves with it, and every rule the
assembler applies with the recorded oracle that decided it. Companion to
[`ag_campaign_schema.md`](ag_campaign_schema.md) s11.1, which is where the
method was first used -- by hand, on four documents -- and
[`corpus.md`](corpus.md) s9, which carries the four adjudications it settled.

---

## 1. The problem this closes

**A decomposition that agrees with itself proves nothing.** Every lane in this
tree asserts an objective against a number, and every one of those numbers was
derived by the same people who wrote the model. AG3 said so about its own ten
goldens in one sentence, and it is the largest gap the corpus recorded:

> **THE ORACLES ARE HAND DERIVATIONS AND WERE NOT MEASURED AGAINST A RUN.**

AG2b2 closed that gap for four documents, by hand. It took each disputed
golden, wrote the whole problem out as ONE Zimpl model -- master plus every
child, `pf_theta` dropped, linking columns renamed through the boundary's
declarations, each root child's objective at the root's authored weight on
`pf_theta` -- compiled it with `zimpl 3.8`, and solved it with CBC 2.10.13
and HiGHS 1.15.1. All four printed the hand oracle, and every disagreement
turned out to be the runtime's. The four assembled files are still in the tree
beside their known-limit fixtures as `monolith.zpl`.

**This pass makes that method a tool.** A user who runs `--agree` and sees
`agree=yes` has independent evidence rather than a habit; a user who sees `agree=no` has
found either a document defect or a runtime limit, which is exactly how AG2b2
found four.

---

## 2. The three things it adds

| | |
|---|---|
| `pf_App --dry-run --deep --monolith <out.zpl>` | assembles ONE Zimpl model equivalent to the decomposed problem and writes it, with the data files its units read, into that file's directory. Prints nothing. Requires `--deep`. |
| `tests/e2e/run_document.sh --agree` | after the lane's run, assembles the monolith, solves it with a CLI solver, prints `monolith=<value> solver=<name> agree=<yes\|no>` against the objective the run produced, and GATES on it |
| ctest `pf_MonolithOracle` | `tests/tools/monolith_oracle.sh` over EVERY document in the tree with a recorded oracle. 34 documents, 34 agreements, on two solvers |

`--monolith` requires `--deep` and that is not a convenience. The assembler
READS the plan the reviewer compiles; a document whose units do not compile has
nothing for a monolith to be equivalent to, and writing one anyway would hand a
user a file that agrees with nothing.

**One Zimpl file, plus data.** A `read "x.data"` cannot be inlined, so the
assembled model is one `.zpl` with every `include` resolved into it and the
`.data` files its units read written beside it. That is the same shape the four
hand-written `monolith.zpl` files have.

---

## 3. The rules, and the oracle that decided each

The assembler is `pf_MonolithAssembler`, DDS-free and solver-free, compiled
into `pf_App` and into one light unit target and into nothing else. **It is a
CHECK, not a repair:** no solver manager, listener or seam is aware it exists,
and running it changes no runtime behavior.

### (a) PRICE / DANTZIG-WOLFE

**A master's staged unit already carries its whole level.** Its source is
UNSTRIPPED -- `pf_StagingPlan.h`'s finding F9, "the master compiles its
published source UNSTRIPPED ... the golden `nested_pf003m/1038_rmp/sources/
Pf.zpl` still contains `include "Sub_01.zpl";`" -- and its compile request
carries every child TEMPLATE. So the master's own compile IS the level's whole
problem, and the `.block` file merely partitions it.

So a **FLAT** price document's monolith is the root master's entry text with
its includes resolved out of its own data files. Nothing else.

A **NESTED** price document needs more, **and that was MEASURED rather than
assumed.** The root's unit carries the MID's template but not the mid's own
inner rows, because the mid compiles those in a unit of its own. Assembled from
the root alone, pf003m does not reach 5.0; assembled from the root PLUS the
mid's unit it does, and golden 3 reaches 6.0. **Every master unit is merged,
root first.**

**Only the ROOT's objective survives.** An inner master's objective is replaced
at run time by the reduced costs arriving from above (the D8 zeroing ruling),
so a monolith that kept it would disagree with a CORRECT decomposition.
`tests/fixtures/pf003m/Pf_003_mono.zpl` states the same rule in its own header
-- "M_rmp.zpl's native objective ... is NOT here ... including it here would
make the oracle disagree with a CORRECT decomposition" -- and that hand file is
the oracle that pinned it.

### (b) RESOURCE / BENDERS

`benders_binding.md` s2.2 states the identity this rule is, in the runtime's
own vocabulary:

    UB = (master objective - c_theta * theta) + c_theta * sum of recourse costs

So: **the epigraph column is dropped**, an authored row that mentions it is
TRANSLATED over the children's recourse (a floor `theta >= L` is dropped; s8,
oracle1, XX-025), the objective keeps its shape with the epigraph **substituted by 0**, and each
resource child's rows and objective are merged in with its **linking columns
renamed to the master's spellings** through that boundary's declarations
(`childSymbol` -> `parentSymbol`).

**The root's Benders children enter at weight `c_theta`** (TIDY-2, B66):
`c_theta` is the objective coefficient the ROOT authors on its epigraph column,
read by `pf_DeepCheck` off the root's own compiled MPS -- the number
`pf_BendersMaster::thetaObjectiveAsAuthored()` reads, and the weight the loop's
incumbent puts on the recourse. It is 1 in every document in the tree, and at 1
the monolith text is byte-identical to the unweighted rule (measured over every
document the assembler accepts: 38 inventory and 39 BH-S monoliths). At
`c_theta = 2` each child's objective is emitted as `2 * (<objective>)`, and a
root that authored `2 * pf_theta` over d2-ben-cbc-clp's children assembles to
77, the loop's own answer, where the unweighted rule gave 40. A mid's objective
is dropped by rule (a), so its children are never weighted.

Substituting `0` rather than rewriting the expression is deliberate: it keeps
the author's expression shape, its sign and its coefficient, none of which an
expression rewriter would be guaranteed to.

The epigraph's name comes from the boundary declaration whose `couplingKey` is
`epigraph`, and defaults to `pf_theta` when the boundary is silent -- which is
`benders_binding.md` s2's own precedence ("load the master model; locate
pf_theta"), the reason `Pf_004b.zpl` declares it in the model and the boundary
carries the entry as well.

### (c) MIXED, and it is NOT a third rule

**A resource child's objective enters the monolith if and only if its parent's
objective did.**

A mid's own objective is dropped by rule (a). Its children's recourse cost is
what its epigraph stood for, so that goes with it. That single sentence is Z46
-- "on the MIXED shape, the inner master must give the epigraph column a ZERO
objective coefficient", "a price parent over a resource child is composed only
with PURE-FEASIBILITY recourse" -- arrived at from the other side, and it needs
no compiled coefficient to evaluate.

The mixed shape was listed as SEVERABLE in this pass's plan. **It is not
severed:** it fell out of composing (a) and (b) with that one sentence, and it
reproduces pf005x's 5.0 and golden 6's 7.0 on both solvers.

### The namespacing rule, and the three exemptions that make it correct

Two units may spell two different things the same way -- both of golden 4's
regions call their leased capacity `cap_base` -- so **everything a non-root
unit declares is namespaced with that unit's service id, and so is every row
name.** A column is EXEMPT, and keeps its spelling, when it is INTERFACE:

1. **an ancestor unit already declared a column of that name.** Full names ARE
   the contract between two levels -- the runtime maps every pricing reply by
   full name -- and the builder's interface-closure rule is what proves the two
   levels agree on them;
2. **it is the `parentSymbol` of a coupling declaration on a boundary this unit
   PARENTS**, which is the same contract pointing downward;
3. **it is the epigraph symbol**, whose column is then dropped outright (its
   authored rows are translated, s8).

A resource child's coupling columns reach case 1 because `childSymbol` is
renamed to `parentSymbol` before the namespacing runs.

**This was found by measurement, not by design.** An earlier draft namespaced a
mid's columns unconditionally, which severs the very links the decomposition is
made of. Golden 3 then answered **4.0 against an oracle of 6.0** -- a CHEAPER
wrong answer, which is the exact shape of failure this campaign exists to
catch, produced by the instrument built to catch it. It is recorded here rather
than quietly fixed.

### (d) ANYTHING ELSE IS REFUSED

    monolith.unsupported_shape

with the pointer of the smallest document node that decides the shape. **The
assembler never approximates.** Today the reachable case is a BINDING it has no
rule for: `price_directed` + `lagrangian` is schema-legal (the schema's own
conditional permits it) and codec-legal (`pf_ProblemGraph_Builder.cpp:458`,
"Lagrangian has no implementation at all and keeps its note"), and a Lagrangian
decomposition dualizes the coupling rows into the objective, so the master's
staged text is NOT the problem that binding solves. `primal_subgradient` is the
same statement on the resource side.

Pinned by `tests/fixtures/deep_adversarial/monolith_unsupported_shape`, which
is golden 1 with `binding` changed on both boundaries and nothing else, run
with `case.flags` carrying `--monolith`. It exits 4 with

    error [monolith.unsupported_shape] /topology/boundaries/shop_to_line_east/binding: ...

Two more shapes are the assembler's own refusals, each where keeping the
author's spelling would change the problem:

* **a column two units share whose lower declaration allows less.** A column
  the level below shares with the level above is declared once, the level
  above's; the level below's declaration is dropped. That loses nothing where
  it allows no less -- a leaf's continuous copy of a binary linking column --
  and is refused where it alone marks the column integer or states a bound
  inside the kept one's (`variable 'x' is declared by service ... as '...' and
  again by service ... as '...', which allows less`): one declaration cannot
  carry both domains. Bounds that are not plain numbers are compared as text;
* **one downward coupling name in two branches.** A symbol a node couples
  downward keeps its authored spelling, so that the node and its child agree
  on it. Two nodes on one line of descent that write the same name mean the
  same column; two that are not -- sibling masters, each with a column of its
  own it calls the same -- would be given ONE column, and the document is
  refused (`the coupling symbol 'P1' is declared downward by node ... and by
  node ..., which are not on one line of descent`). The epigraph is not a
  column of the monolith and is not counted.

Two more shapes are refused before the assembler is reached, and are therefore
NOT its refusals:

* **a query, spawn or auto placement.** `--monolith` requires `--deep`, and
  `--deep` refuses an unresolved placement with `placement.deep_requires_
  explicit`, because a dry run mints placeholder service ids while the
  document's data is keyed by real ones. `examples/Pf_002.problem.json`,
  `tests/fixtures/wb002/*` and the pack's golden 10 are all in that class, and
  all three were MEASURED to be rather than assumed;
* **a hybrid downward paradigm**, refused by the codec
  (`topology.mixed_downward_paradigms`).

---

## 4. The proof: every recorded oracle in the tree, reproduced

`tests/tools/monolith_oracle.sh`, run against the real `pf_App`. Each row is
the ASSEMBLER's output compiled by `zimpl` and solved by **both** CBC 2.10.13
and HiGHS 1.15.1, with the two required to agree with each other before either
is compared to the oracle.

| Document | Shape | Oracle | CBC | HiGHS | agree |
|---|---|---|---|---|---|
| `pfi001` | flat DW, all inline | 8.0 | 8.0 | 8 | **yes** |
| `pf003m` | nested price | 5.0 | 5.0 | 5 | **yes** |
| `pf003m_scopes` | nested price, returnScopes | 5.0 | 5.0 | 5 | **yes** |
| `pf004b` | flat Benders | 40.0 | 40.0 | 40 | **yes** |
| `pf005x` | mixed | 5.0 | 5.0 | 5 | **yes** |
| `pfe001` | flat DW | 6.0 | 6.0 | 6 | **yes** |
| `pfe001_mixed` | flat DW | 6.0 | 6.0 | 6 | **yes** |
| `pfe001_defaults` | flat DW | 6.0 | 6.0 | 6 | **yes** |
| `pfe001_certify` | flat DW, certification | 6.0 | 6.0 | 6 | **yes** |
| `pfe004h` | flat Benders, highs recourse | 40.0 | 40.0 | 40 | **yes** |
| `pfe004h_fallback` | flat Benders, fallback | 40.0 | 40.0 | 40 | **yes** |
| `pfe006` | flat DW | -61.0 | -61 | -61 | **yes** |
| `pfe006_farm` | flat DW, speculation | -61.0 | -61 | -61 | **yes** |
| `pfe006_debt` | flat DW | -61.0 | -61 | -61 | **yes** |
| `pfe006_sampled` | flat DW | -61.0 | -61 | -61 | **yes** |
| `pfe006_escalate` | flat DW | -61.0 | -61 | -61 | **yes** |
| `wb001` | nested price | 5.0 | 5.0 | 5 | **yes** |
| `wb003_repeat` | nested price, runSpec | 5.0 | 5.0 | 5 | **yes** |
| `wb003_continuous` | nested price, runSpec | 5.0 | 5.0 | 5 | **yes** |
| `wb003_logs` | nested price, observability | 5.0 | 5.0 | 5 | **yes** |
| `wb003_scopes` | nested price, returnScopes | 5.0 | 5.0 | 5 | **yes** |
| golden 1 `flat_dw` | flat DW | 11.0 | 11.0 | 11 | **yes** |
| golden 2 `mathematical_form` | flat DW | 9.0 | 9.0 | 9 | **yes** |
| golden 3 `nested_price` | nested price | 6.0 | 6.0 | 6 | **yes** |
| golden 4 `flat_benders` | flat Benders | 17.0 | 17.0 | 17 | **yes** |
| golden 5 `foreign_aml` | flat Benders | 18.0 | 18.0 | 18 | **yes** |
| golden 6 `mixed` | mixed | 7.0 | 7.0 | 7 | **yes** |
| golden 7 `legacy_zimpl` | flat DW | 14.0 | 14.0 | 14 | **yes** |
| golden 8 `patch` applied | flat DW | 10.0 | 10.0 | 10 | **yes** |
| golden 9 `flat_dw_engines` | flat DW, 4 leaves | 19.0 | 19.0 | 19 | **yes** |
| `known_limit_benders_aggregate_stall` | flat Benders | 17.0 | 17.0 | 17 | **yes** |
| `known_limit_dw_four_leaves` | flat DW, 4 leaves | 19.0 | 19.0 | 19 | **yes** |
| `known_limit_mid_infeasible_mode` | nested price | 6.0 | 6.0 | 6 | **yes** |
| `known_limit_mid_inner_resource_infeasible` | mixed | 7.0 | 7.0 | 7 | **yes** |

**34 of 34.** The last four rows are AG2b2's own four hand assemblies, now
produced by the tool instead of by a person, and they reproduce the same four
numbers.

Every oracle in that table is TRANSCRIBED from somewhere else in the tree --
an assert script's `ORACLE`/`ORACLE_OBJ`, or the golden's own
`problem.metadata.expectedObjective` -- and not one was invented here. **No
oracle was edited, and none will be:** an assembled monolith that cannot
reproduce a recorded oracle is an AMBER ON THE ASSEMBLER, which is wrong until
proven otherwise. `monolith_oracle.sh` says exactly that when it fails.

### The four documents the protocol has NOTHING to say about

`examples/Pf_002.problem.json` (5.33), `tests/fixtures/wb002/Wb_002_spawn` and
`Wb_002_auto` (5.33), and the pack's golden 10 (11.0) all carry unresolved
placements. `--deep` refuses them, so `--monolith` never runs. That is a
capability statement about the reviewer, made in AG1c and unchanged here.

`pf001` and `pf002` have no `pf.problem_definition.v1` document at all -- the
legacy scenario lane launches `pf_App --demo` and `App.cpp`'s
hardcoded graph is what runs -- so there is no staging plan to assemble from.

---

## 5. `--agree`, and what a `no` means

    $ tests/e2e/run_document.sh --problem <doc> --source-root <dir> \
          --expect 17.0 --agree

    objective=25.0
    oracle=17.0 agree=no
    monolith=17.00000000 solver=cbc agree=no
    INFO  agree: the MONOLITH reproduces the oracle 17.0 and the RUN
    INFO  agree: reported 25.0. That is the shape of a RUNTIME LIMIT.

That is golden 4, measured this pass, and it is AG2b2's hand diagnosis
mechanized. **Which side matches the hand oracle is what tells a document
defect from a runtime limit:**

| monolith vs oracle | run vs oracle | what it is |
|---|---|---|
| agrees | agrees | nothing to see |
| agrees | disagrees | **a RUNTIME LIMIT** -- the problem was right and the decomposition did not solve it |
| disagrees | disagrees | suspect the ASSEMBLER first, then the DOCUMENT |
| disagrees | agrees | suspect the ASSEMBLER; the run and the oracle already agree |

**`--agree` GATES.** A lane asked to check agreement and told `agree=no` exits
non-zero. Without the flag not one byte of the lane's behavior changes, which
is why `pf_DocumentLane` -- the registered ctest -- does not pass it and is
unaffected. A SKIP does not gate: a machine with no CLI solver has said nothing
about the arithmetic.

**ONE IMPLEMENTATION.** `run_document.sh --agree` does not reimplement the
assemble/compile/solve step; it calls `tests/tools/monolith_oracle.sh`'s ad-hoc
mode against the source root it just ran -- not a re-staged copy, because a
re-stage would judge a different directory than the run used. That is the same
argument `authoring_survey.md` s4.2 makes about `stubSourceOf()`: two
implementations, three behaviors.

---

## 6. `pf.coupling_manifest.v1` -- the emit-only manifest (T3)

`pf_App --dry-run --deep --dump-staging <dir>` also writes
`<dir>/<serviceId>_<role>/manifest.json` per compiled unit. Schema:
[`pf_coupling_manifest.schema.json`](../../pf_coupling_manifest.schema.json),
at the repository root beside `pf_problem_input.schema.json` and the two other
schemas the tree publishes.

**Why it exists.** Every hard defect this campaign has found was a NAME
question -- a row assigned to the wrong child because a substring scan reached
one id first (G1/Z29), a sibling's column folded into the wrong block's
proposal (G2/Z30), a coupling symbol that resolves on one side of a boundary
and not the other (Z42). The answers all exist, in the `.tbl`, in the `.mps`
column order, in the map `pf_BlockPlan::generate` builds and in the boundary's
declarations -- in four different places, in four different formats, none of
them written down after a run.

Per unit it carries:

* **`symbols`** -- every symbol the compiled model declares, in the `.tbl`'s own
  order: `fullName` (what the author wrote, expanded), `emittedName` (the
  abbreviated `.mps` name), `index`, `kind`, `isCoupling` and its `couplingKey`
  (the first; `couplingKeys` lists every key the node's boundaries give the
  symbol), `ownerServiceId` / `ownerNodeId` (a row named `rmp...` is the
  master's, as the runtime files it), and `block`;
* **`blocks`** -- per block, the child service and node, its column and row
  indices, and its **`reducedCostOrder`**: the order the parent packs a block's
  reduced costs in and the child unpacks them in. That is the one WIRE fact in
  the file; everything else describes a model;
* **`couplingCorrespondence`** -- every declaration on a boundary this unit's
  node is on, with the side this unit is.

**Three of its four sources are products of a COMPILE**, which is why it needs
`--deep` as well as `--dump-staging` and why it lives in `pf_DeepCheck`. A unit
that did not compile gets NO manifest rather than half of one.

**The block map comes from the runtime's OWN generator.** The manifest calls
`pf_BlockPlan::generate()` -- plan decision A3, the same entry point the
conformance rules call -- rather than restating its rules. `ownerServiceId`
likewise REPRODUCES Z22's first-in-file substring scan rather than tightening
it: the manifest says what the runtime would do, not what it ought to do, and
the hazard in that rule is exactly what `zimpl.row_spans_two_children` refuses.

**NOTHING READS IT.** No refusal consults it, no exit status depends on it, and
`pf spec import`, `pf run` and every solver manager are unaware it exists. That
is plan decision A5: a field emitted before anything reads it is a shape no
test holds to account, so this pass emits it, states its schema, and stops.

**The parity goldens do not move, and the mechanism is not an ignore rule.**
`pf_StagingParity` runs `pf_App --dry-run --dump-staging <dir>` with **no**
`--deep` (`tests/tools/staging_parity.sh:307`), so its run never reaches this
code and no `manifest.json` is ever written into a directory its `diff -r`
compares. The file is not produced, which is stronger than being ignored: an
ignore rule can be wrong about a file that exists.

---

## 7. What this pass does NOT claim

* **It fixes no runtime limit.** The Benders aggregate stall is still
  `F-AG2b2-1`, still ledgered, still not patched. The assembler is a CHECK: it
  is what makes the stall visible from outside, and `--agree` now names it in
  two printed lines, but the two solver managers are unchanged.
* **It does not claim the assembler is right in general.** It claims 34
  documents, four shapes and two solvers. A shape outside those four is
  refused, not approximated, and that is the whole content of the claim.
* **It does not claim `--agree` proves a document correct.** It shows the
  DECOMPOSITION reached the monolith's status and optimum -- evidence that it
  solved the same problem, not a proof of it: a dropped row or a lost
  integrality can leave both equal. If the document
  models the wrong thing, both agree and both are wrong; that is what an oracle
  is for and why the table above compares against oracles the assembler did not
  write.
* **It does not consume the manifest anywhere**, and it does not claim the
  manifest's shape is final. `pf.coupling_manifest.v1` has one producer and no
  consumer by design.
* **No schema byte moved**: `pf_problem_input.schema.json` is unchanged against
  `fr-complete-v1`. No `pf_BlockPlan` byte, no `lanes.txt` byte, no new matrix
  lane, no golden's arithmetic, and no oracle anywhere in the tree.

---

## 8. The oracle made honest (oracle1, 2026-09-27; queue row 19.B01)

BH-2's R8 read (bh2r8f) found the instrument itself wrong four ways and too
loose a fifth. This section is the rules as they stand after oracle1; it
changes what the oracle SAYS, not what the product computes.

**The sense is the author's (XX-007).** The assembler records the ROOT's
objective keyword and emits it: a `maximize` document assembles into
`maximize pf_monolith_objective:`, a `minimize` one into `minimize` exactly as
before. Before this pass every monolith minimized, so the oracle of a maximize
document was its MINIMUM (max-dw: `monolith=5.00000000` against the true 9;
now `monolith=9.00000000`). Whether the product may run a maximize document is
review1's (D2); the oracle reports the document as written (D-A). The sense is
read from the root in both paradigms; a child's keyword is never consulted.

**An authored epigraph row is translated, not dropped (XX-025, the oracle
half).** In a master row the epigraph symbol stands for the TOTAL recourse
cost, the sum of the children's objective expressions the assembler already
emits. The row is held until that master's resource children are emitted and
is then written with the symbol replaced by that sum, parenthesized, so the
row's own coefficient multiplies it: `pf_theta <= 38.5` becomes
`((cost_A) + (cost_B)) <= 38.5` and `2*pf_theta + y1 <= 40` becomes
`2*((cost_A) + (cost_B)) + y1 <= 40`. The root's c_theta is not involved (it
weights the objective, B66); theta IS the total. A CEILING written in the
epigraph's own declaration (`var pf_theta real >= 0 <= 38.5;`) limits the
recourse exactly as that row does, and is kept as one: the column is dropped
and the row `<symbol>_ceiling: <symbol> <= 38.5` is translated with the
master's other rows on the epigraph. One shape is still dropped: a
FLOOR, `theta >= L` or `L <= theta` with the symbol alone on its side. Beside
the loop's own epigraph (theta >= Q(y)) a floor makes theta >= max(L, Q(y)) and
says nothing about Q(y); translating it would demand Q(y) >= L, which is a
different problem (xxr5_theta_floor's `pf_theta >= 0` over a NEGATIVE recourse
would stop reaching its -5). A PRICE document has no epigraph symbol, so
nothing is held and nothing is translated. thetarow-ben's monolith is now
infeasible, as the document is.

**The monolith is a status first (XX-024).** `monolith_oracle.sh` reads each
CLI solver's own status line, as measured on this tree's CBC 2.10.13 and HiGHS:

| solver | optimal | infeasible | unbounded | anything else |
|---|---|---|---|---|
| CBC | `Result - Optimal solution found`, `Optimal - objective value` | `Result - Linear relaxation infeasible`, `Result - Problem proven infeasible`, `Problem is infeasible`, `Primal infeasible - objective value` | `Result - Linear relaxation unbounded`, `Problem is unbounded`, `Dual infeasible - objective value` -- on an LP with NO integer column only (on a MIP they speak of the relaxation) | `unknown` (e.g. `Pre-processing says infeasible or unbounded`) |
| HiGHS | `Model status : Optimal` (LP), `Status Optimal` (MIP) | `... Infeasible` | `... Unbounded` | `unknown` (e.g. `Primal infeasible or unbounded`) |

CBC is asked first and HiGHS second, as before; the first solver that PROVES a
status is reported, and when both prove one they must agree (a different
status, or two optimal values outside the tolerance, is the "solvers disagree"
failure). `monolith=` is then exactly one of `<value>` (a proven optimum, and
only then a number), `infeasible`, `unbounded`, or `unknown` (neither solver
proved anything). HiGHS prints `Objective value : 0` beside `Model status :
Infeasible`; that 0 is no longer read (inf-lp: `monolith=0.0000000000e+00
agree=yes` before, `monolith=infeasible` now). The line keeps its shape (D-B):
`monolith=<value|status> solver=<name> agree=<yes|no|unproven>`.

**Every comparison is status first (XX-026).** One rule, in
`run_document.sh` (`oracle=` and `monolith=`), `assert_document.sh` (the oracle
note) and `tests/tools/bhs/run_config.sh` (the ladder's SOLVE-* outcome), on
the RUN's envelope status:

| run status | oracle a number | oracle `infeasible` / `unbounded` | oracle `unknown` |
|---|---|---|---|
| `optimal` | the relative rule below: `yes` / `no` | `no` | `unproven` |
| `infeasible` / `unbounded` | `no` | `yes` iff the same word | `unproven` |
| `iteration_limit`, `time_limit`, `feasible`, `error`, none | `unproven` | `unproven` | `unproven` |

An unproven lane ends `RESULT: UNPROVEN` and exits non-zero; the ladder records
SOLVE-UNPROVEN (beside S-012's round-evidence SOLVE-UNPROVEN, which is
unchanged). An incumbent at a limit is not an answer however close it is.

**The tolerance is relative (XX-008, the oracle half).**
`|run - oracle| <= max(1e-6 * |oracle|, 1e-9)`, in the three places above and in
`monolith_oracle.sh`'s own inventory and cross-solver checks. 0.005 absolute
said `agree=yes` to small-dw's 6e-7 against 5e-7; it now says `no`, and the
product's answer there stays wrong until BND-D. Predicted before the edit and
confirmed after: none of the 34 inventory rows, the 35 kind=solve ladder
records or the reference's objective lines moves.

**What `--agree` means now.** `agree=yes` is a statement that the run PROVED an
answer and the independent monolith proved the same one: the same status, and
for an optimum the same number to one part in a million.
