# Reviewer conformance I (pass AG2b)

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

The document lane, the silent-wrong-answer rules, and the coverage advisory. What
the reviewer now refuses that it did not, what it deliberately labels rather than
refuses, and -- the part that took a lane to find out -- which of pass AG3's ten
hand oracles the runtime actually reproduces.

Companion to [`deep_flag.md`](deep_flag.md) (AG1c: the reviewer that compiles),
[`corpus.md`](corpus.md) (AG3: the ten goldens whose oracles nothing had run),
[`authoring_survey.md`](authoring_survey.md) s5 (the gap list these rules come
from) and
[`zimpl_authoring_conventions.md`](zimpl_authoring_conventions.md) (the rules
themselves, each cited at its site).

---

## 1. What was left, and what this pass adds

AG1c gave the reviewer a compiler. It said so about its own scope:

> **No conformance rule.** Every `zimpl.*` row of the AG ratchet's section 3.1
> stays `planned` for AG2. The reviewer reports what the COMPILER said; it
> checks no authoring convention of its own.

AG3 gave the corpus ten deep-valid goldens, and said so about its own:

> **NO GOLDEN WAS RUN, so no oracle here is measured.** ... The reason is a
> measurement, not an omission. `tests/e2e/run_generalized.sh` does NOT accept an
> arbitrary document.

This pass closes both, and the second one turned out to matter more than the
first.

**It adds the DOCUMENT LANE** -- `tests/e2e/run_document.sh` plus its assert --
which runs any deep-valid definition end to end from a document path and a source
root, deriving the constellation from the document's own explicit service ids.

**It adds SEVEN conformance rules** behind `--deep`, on the compiled artifacts,
including the two `authoring_survey.md` s5 ranks first and second of ten -- the
two that a lane catches only by giving the wrong number, and rows 1 and 2 of that
list are the two "that a lane may not catch at all".

**It adds the COVERAGE ADVISORY**, which refuses nothing.

**It does not touch the schema**, and `pf_problem_input.schema.json` is unchanged
against `fr-complete-v1`.

---

## 2. THE DOCUMENT LANE

```
tests/e2e/run_document.sh --problem <doc> --source-root <root>
    [--expect <objective>] [--domain N --inforepo-port P]
    [--timeout S] [--workdir DIR] [--keep] [--record-coverage]
```

It prints the normalized verdict lines every matrix lane prints -- the same
verdict-line grep and the same nine-rule `tests/tools/norm.sed` that
`tests/tools/ag_matrix.sh` applies -- plus one `objective=<value>` line, and with
`--expect` also `oracle=<value> agree=<yes|no>`. It exits 0 on Optimal and a
clean assert, non-zero otherwise.

**It is a TOOL, not a matrix anchor**, and it is deliberately NOT in
`tests/tools/lanes.txt`: a lane whose argument is a document has no one
normalized output to be stable against. Its runs are RECORDED.

### The four differences from `run_generalized.sh`, each derived rather than invented

| # | `run_generalized.sh` | `run_document.sh` |
|---|---|---|
| 1 | stages a FIXED seven directories and trusts the document's ids to match the tracked `.ini` files | reads the document's EXPLICIT ids and WRITES them into the staged `.ini` files |
| 2 | `REGISTRANTS=(ovr rmp sub1 sub2 sub3)`, a literal | one RMP directory per master root-down (`rmp`, `rmp2`, ...), one Subprob directory per leaf in descending id order |
| 3 | installs `app/Pf.zpl` from a FILE, always | installs `Pf.zpl` only when the ROOT master's model is a file; otherwise scrubs `app/` of every `.zpl` |
| 4 | one hardcoded oracle in its assert | the oracle is a PARAMETER and the run is a MEASUREMENT |

**Difference 2 is `run_nested.sh`'s own recipe, generalized.** That lane already
stages a second RMP service and states why there is no tracked `rmp2/`:

> rmp2 is staged from the tracked rmp directory and then given M's service id.
> There is no tracked rmp2/: a second RMP service differs from the first ONLY in
> that id, and a second checked-in directory would be a copy that drifts.

**A MID takes ONE process, not two.** Its master half and its sub half share one
service id, and `pf_StagingPlan.h` says why the sub half needs no directory of its
own: a `MidSubHalf` "produces NO compile unit of its own: the module is carried to
the mid on the mid's RMP_MODULE instead". `run_nested.sh`'s six registrants for a
five-node topology are the same fact counted.

**`lib.sh` is EXTENDED, not edited.** `pf_lib_binary_for` and `pf_lib_banner_for`
enumerate `rmp|rmp2` and `sub1|sub2|sub3` by name and cannot answer for `rmp3` or
`sub4`. The lane asks `lib.sh` first and falls back to `lib.sh`'s own two answers
for any `rmp<N>` / `sub<N>`.

### The assert is the first in this directory that cannot know its instance

`assert_generalized.sh` hardcodes `ORACLE_OBJ=5.33`; `assert_inline.sh` hardcodes
`ORACLE=8.0`. This one is handed an arbitrary document, so it splits its checks:
the instance-independent ones are asserted (exit 0, an envelope, status optimal,
distributed pricing, no rejected command, no unnamed compile, no
`ExternalProcessFailed`), and **the oracle comparison is REPORTED, not asserted**.
A disagreement is a FINDING for the review. An assert that failed on it would
invite editing the golden to go green, which is the one thing this pass must not
do.

**The participation mark is PARADIGM-DEPENDENT, and getting that wrong produced a
false finding before it was fixed.** A price child answers with a
`pf_SubprobSolution`; a resource child answers with a CUT, which
`assert_resource.sh` counts as `PF_CUT_SENT:`. Counting the price mark on golden
4's two Benders regions reported zero participation for children that had each
answered twice. The role each leaf plays is in the lane's own `derived.txt`, so
the mark is now chosen per leaf.

### The smoke: `pfi001`

```
$ tests/e2e/run_document.sh --problem tests/fixtures/pfi001/Pfi_001.problem.json \
      --source-root tests/fixtures/pfi001 --expect 8.0 \
      --domain 260 --inforepo-port 12360
  rmp  <- pf_Rmp_Service_Id.ini     = 1038   (root    priceMaster     model=pfi001_master level=0)
  sub1 <- pf_Subprob_Service_Id.ini = 10058  (child_a priceSubproblem model=pfi001_child  level=1)
  sub2 <- pf_Subprob_Service_Id.ini = 10048  (child_b priceSubproblem model=pfi001_child  level=1)
  installed NO model file (root model is INLINE; AG2a's default names it Pf.zpl)
...
ASSERT PASS  (document) -- 10 check(s)
objective=8.0
oracle=8.0 agree=yes
RESULT: PASS (document pfi001/Pfi_001.problem.json, 3s)
```

The all-inline fixture, run from its document, agreeing with the hand oracle AG2a
derived for it.

---

## 3. THE GOLDENS RUN -- and this is the pass's largest finding

Goldens 1, 3, 4 and 6 were each run ONCE through the lane with `--expect` set to
the hand oracle in the document's own `problem.metadata`. **One of the four
agrees. Three do not.**

| # | Golden | Hand oracle | Measured | `agree` | What the RUNTIME said |
|---|---|---|---|---|---|
| **1** | `natural_language/flat_dw` | 11.0 | **11.0** | **yes** | `ASSERT PASS (document) -- 10 check(s)`, `RESULT: PASS` |
| **3** | `natural_language/nested_price` | 6.0 | *(none)* | no | timed out at 294s; `transport.write_failed` at **round 59** on both of the mid's children |
| **4** | `natural_language/flat_benders` | 17.0 | **25.0** | no | `status=feasible`, `bestBound=15.0`, `gap=10.0`; *"The resource loop stalled: a full round added no cut while the bounds were still apart. The incumbent is feasible but not proven optimal."* |
| **6** | `natural_language/mixed` | 7.0 | *(none)* | no | timed out at 295s; `solver.invalid_result origin=10058 ... the local subproblem solve failed` |
| 9 | `natural_language/flat_dw_engines` | 19.0 | *(see s3.3)* | -- | -- |

**NOT ONE BYTE OF ANY GOLDEN WAS EDITED.** Standing rule R11 is explicit that a
disagreement is a finding and which side is wrong is the review's to decide, and
this memo does not decide it.

### 3.1 The lane was CONTROLLED before any of this was attributed to a golden

A lane that cannot run a mid would produce exactly golden 3's symptom, so the
question "is this the lane or the document" had to be answered by measurement
rather than by argument. The control is the tree's own nested and mixed fixtures
put through the SAME lane -- see s3.4 for the result.

### 3.2 What each disagreement looks like, precisely

**Golden 4 is the clean one, and it is the most informative.** The run completed,
exited 0, both regions sent two cuts each, `continuous recourse confirmed` on
both, and the reviewer had passed the document. What the runtime reports is a
STALL, in its own words, with the numbers beside it: the incumbent is 25.0, the
bound is 15.0, and the hand oracle 17.0 sits BETWEEN them. Round 1 installed an
aggregate optimality cut (`recourse=27`, the sum of the two children's 12 and 15);
round 2 added `no_cut` from both children while the gap was still 10.0. So the
document is valid, executable, reviewed, and its Benders loop does not close on
this formulation.

**Goldens 3 and 6 did not finish.** Golden 3's mid ran 59 inner rounds and then a
DDS write was refused; golden 6's direct leaf reported `the local subproblem solve
failed` at iteration 0. Neither produced an objective, so neither can be compared
with its oracle at all.

### 3.3 One corroboration worth naming, because two independent instruments agree

Golden 6's failing leaf is `leaf_l`, and its engine is `clp` at a
`priceSubproblem` at level 1. That is one of the two triples the coverage advisory
independently flagged as EXECUTABLE and UNPROVEN on this very document -- derived
from the lane table, with no knowledge of any run. The advisory said "no lane has
ever run this"; the lane then ran it and it did not answer. That is what an
advisory is for, and it is the strongest evidence in this pass that the advisory
is measuring something real rather than restating the table.

The same triple, and `cbc@priceSubproblem@1`, are the two the advisory raises on
golden 9 -- whose tanks 2 and 3 bind exactly those engines.

### 3.4 What this hands the review

* **Golden 1's oracle is now MEASURED**, and it is the first oracle in the corpus
  that is. Its row is in `tests/e2e/coverage.tsv`.
* **Goldens 3, 4 and 6 have a measured verdict and it is not their oracle.** The
  review owns the question of which side is wrong. Nothing in this pass presumes
  an answer, and no golden, no oracle and no `problem.metadata` byte was touched.
* **The instrument now exists**, so any repair can be re-measured in one command.

---

## 4. THE RULES

Seven landed, two declined on measurements, all behind `--deep` and none in the
codec. Plan decision A15 is why none is codec-eligible: every one of them needs a
COMPILED artifact, and the codec has none.

| Code | Rule | Pointer | Pinned by |
|---|---|---|---|
| `zimpl.row_spans_two_children` | **G1/Z29.** A non-`rmp*` `.tbl` row carrying two of the master's children's ids. An id is carried only as a WHOLE TOKEN (Z22 since plan1: `pf_CarriesIdToken`, `pf_ServiceIdToken.h`, the block plan's own function), so leaves at 1005 and 10058 do not trip it | `/resources/models/<n>/source` | `rule_row_spans_two_children`; `pf_DeepCheck_Tests` `testTheIdIsAWholeToken` (xxb1-idsub accepted) |
| `zimpl.objective_leaks_sibling_columns` | **G2/Z30.** A unit whose compiled model declares a column carrying a foreign service id | `/resources/models/<n>/source` | `rule_objective_leaks_sibling_columns` |
| `zimpl.constraint_region_scope` | **G3/Z13.** A non-`rmp*` row inside the markers, or an `rmp*` row outside | `/resources/models/<n>/source` | `rule_constraint_region_scope` |
| `zimpl.block_unassigned` | The runtime's own block generator refused this master's compiled artifacts | `/resources/models/<n>/source` | `rule_block_unassigned` |
| `zimpl.column_spans_two_blocks` | **Z57** (review1c, S-3; plan1 Q4). A column with coefficients in the rows of TWO of the master's children's blocks, each row's block the child id it carries as a whole token (Z21, Z22): under Z28 (DIP's rule) the column is active in both blocks, each prices its own copy, and nothing ties them. Read from the `.tbl` and the MPS COLUMNS section, like `zimpl.column_unblocked`; the message names the column and both blocks with one row each, and the repair (Z29) | `/resources/models/<n>/source` | `pf_DeepCheck_Tests` `testAColumnInTwoBlocksIsRefused` on bh2 `twoblocks-dw` (refused), `smoke-d2-dw` and `xxb1-idsub` (not); its runtime twin at the RMP's setup (review1d): `pf_BlockPlan_Tests` `testColumnInTwoBlocksIsRefused` |
| `zimpl.stub_origin_infeasible` | **cert1 (C-4a, B89).** A block whose rows in a PRICE master admit the origin -- every one satisfied at x = 0 and every column in them bounded to admit 0, which is what a `<= 1` stub does -- while its subtree excludes it: a row or column bound of the child's compiled model, or of any descendant's, is violated at x = 0. A nested price master's own stub rows for its children, and their prefaced copies in its children's models, are not evaluated (they constrain which inner column is chosen, not whether the block's interface can be zero; origin-d3). DIP checks recomposed points against the master's copy of the block rows, so under such a stub it takes the empty master's recomposition (every lambda 0) as an incumbent no block proposed. Names the block and the first violated row or bound; repair `== 1`, or make the origin feasible for the block. A `<= 1` stub over a block that admits the origin stays legal. The runtime twin is `pf_DecompApp::APPisUserFeasible()` (`solver.incumbent_not_proposed`) | `/resources/models/<master>/source` |
| `zimpl.column_unblocked` | **ADVISORY** (plan1, P-3; changes no exit). A COSTED column whose name carries a child's id and which appears in no block row: the master's own column under Z28 (DIP's rule), priced by the master, not by the child its name suggests. Unreachable until plan1 (s4.4) | `/resources/models/<n>/source` | `pf_DeepCheck_Tests` `testAColumnInNoBlockRowIsNamed` (xxb5-rowless named twice; const-dw, mo-dw, xxb6-global silent) |
| `coupling.symbol_unresolved_master` | **Z42's rule on the side the runtime does not check** | `/topology/boundaries/<id>/coupling/declarations/<n>/parentSymbol` | `rule_symbol_unresolved_master` |
| `coupling.symbol_unresolved_child` | **Z42** itself, moved to review time | `.../declarations/<n>/childSymbol` | `rule_symbol_unresolved_child` |
| `zimpl.integer_recourse_column` | **Z44.** An integer column in a resource subproblem's compiled model | `/resources/models/<n>/source` | `rule_integer_recourse_column` |
| `zimpl.recourse_cost_not_pure_feasibility` | **Z46.** The mixed shape's inner master must give the epigraph a zero objective coefficient | `/resources/models/<n>/source` | `control_recourse_cost_codec`, as an **ABSENCE** |
| `zimpl.theta_floor_unproven` | **Z52** (bend1, D6). The epigraph's floor on a resource master whose epigraph is costed must PROVABLY never bind (s4.7 below) | `/resources/models/<n>/source` | `pf_DeepCheck_Tests` `testTheThetaFloorArithmetic`; the bh2 fixtures neg-ben, xxr5_theta_floor, neg-ben-free (refused) and neg-ben-bounded (accepted); the loop's twin since bend2 (`benders.theta_floor_unproven`, s4.7) |
| `benders.root_epigraph_uncosted` | **Z53** (review1, V-7, XX-009). A resource ROOT master's compiled objective must give its epigraph column a POSITIVE coefficient: zero (or none) drops every recourse cost, and a negative one rewards it; the column is found and read exactly as `rootEpigraphWeightOf()` reads it (s4.8 below) | `/resources/models/<n>/source` | `pf_DeepCheck_Tests` `testARootMustCostItsEpigraph`; bh2 notheta-ben (refused), neg-ben-bounded (accepted); the loop's round-1 twin (`pf_BendersMaster_Tests` `testARootCostsItsEpigraph`) |

### 4.1 ONE IMPLEMENTATION -- the checks call the runtime's own routing

The block rules **CALL `pf_BlockPlan::generate`** on the reviewer's compiled
master artifacts. They do not re-implement routing, and that is plan decision A3
with `authoring_survey.md` s4.2 as its argument: `stubSourceOf()` was already a
second implementation of a neighboring convention, and **"Two implementations,
three behaviors"** was the measured result. A third implementation living in the
reviewer would reproduce that defect one level up -- the reviewer would pass
documents the runtime misroutes, or refuse documents it does not.

`pf_BlockPlan.cpp` is **unchanged by this pass, not one byte**, which is what
keeps `pf_BlockPlan_Tests`'s byte-equal `.block` oracles meaningful. The only
build change is the link edge: it was compiled into `pf_RmpService` and
`pf_BlockPlan_Tests` only, and calling it from `pf_DeepCheck` needs it on the two
targets that compile `pf_DeepCheck.cpp`. It carries no new dependency.

### 4.2 BOTH standard streams are captured around the call, and that was a MEASUREMENT

`pf_BlockPlan.cpp` inherited `genBlockFile()`'s `#if Debug_Output >= 1` writes and
`pf_Globals.h:37` defines `Debug_Output` as `1`. **The first sweep of this pass
caught the consequence: calling `generate()` put 417 bytes of `genBlockFile()` and
MPS-column tracing onto `pf_App`'s STDOUT, on a document that PASSES.** That
breaks AG1c's flag-off byte claim and the rule that a passing `--deep` adds
nothing.

The fix is the one AG1b already applied to the round trip for the identical
reason -- follow-up F-D, `pf_Submit_Flow.cpp:1388-1409`, where `pf_GraphMap`'s
reader "is full of `#if Debug_Output == 1` writes" -- so the reviewer points both
`std::cout` and `std::cerr` at local sinks for the duration of the call,
**discards them on success and surfaces them on failure**. `std::cerr` is captured
for a second reason as well: `PF_RETURN_ERROR_NATIVE` writes a structured JSON log
record there before `generate()` returns false, and that record IS the message the
reviewer builds -- so the refusal carries the generator's own words rather than a
paraphrase, and a raw log record never reaches a user's stderr.

### 4.3 The block rules are gated to the PRICE path, and that is not a detail

`genBlockFile()` is the RMP's price setup. A RESOURCE master runs no block
generator at all, which `corpus.md` s2 records from the other direction ("A
RESOURCE master runs no block generator, so pf005x has no `inner/` directory and
needs none"). Running the block rules over a Benders master would refuse a correct
document for lacking a file it is right not to have. `pf_StagingPlan::NodeRole`
deliberately does not distinguish a price master from a resource one -- the
staging rules are the same for both -- so the paradigm is read from the DOCUMENT,
which is the one place that says which of the two a master is.

### 4.4 TWO RULES WERE DECLINED ON MEASUREMENTS, and both measurements are here

**`zimpl.unguarded_per_child_row` (G4/Z31) is UNDECIDABLE AT TEXT LEVEL.** Two
facts, both measured against the tree:

1. **The per-child id SET NAME IS AUTHOR-CHOSEN.** The tree carries
   `subprob_ids` (67 sites), `inner_ids` (7) and `line_ids` (golden 3's inner
   level). Nothing in the text says which set was read from the `per_service_id`
   collection.
2. **The rule is CONDITIONAL ON THE DATA, not on the text.** Z31: *"It is a no-op
   for a flat topology."* An unguarded row is a defect only when some id has no
   data at that level, so a text rule would refuse correct documents -- and most
   documents in this tree are flat.

Evaluating that condition IS compiling, which the reviewer already does: an
unguarded row that matters arrives as `zimpl.compile_failed` with Zimpl's own
`Error 106: Empty LHS`, and the repair protocol already names the guard as its
repair. G4 is ledgered `undecidable at text level` and NOT landed.

**`zimpl.column_unblocked` WAS UNREACHABLE BY CONSTRUCTION, AND SINCE plan1 IT IS
AN ADVISORY.** What follows first is AG2b's measurement, kept as it was recorded,
then what changed.

AG2b: the rule would have
been "a column in `unblockedNames` that is not master-owned", and there is no such
column:

* **A column's block comes from the id in its OWN FULL NAME**, not from the rows
  it appears in (`pf_BlockPlan.cpp:341-351` scans the `.tbl` `v` row's full name
  for a `subprobs.data` id and looks that id up in `id_2_blk`). So a column
  carrying a child id is BLOCKED, and `unblockedNames` holds exactly the columns
  carrying NO child id -- which is precisely Z28's master-owned set. The
  intersection the rule tested is **empty**.
* The one nearby defect that IS real -- a column naming an id with no constraint
  row -- is Z24, and the generator already REFUSES it, arriving here as
  `zimpl.block_unassigned`.

**Measured, not reasoned from the headers.** An adversarial was authored that
declares `SPARE[choices]` -- a column family indexed over the child ids, appearing
only in an `rmp_*` row so Z21 routes that row to the `-1` placeholder. Its
compiled master `.tbl` shows all four `SPARE` columns carrying a child id, so all
four were BLOCKED and `unblockedNames` came back empty:

```
zimpl	v       4	SPARE$@4	"SPARE$10058$a1"
zimpl	v       5	SPARE$@5	"SPARE$10058$a2"
zimpl	v       6	SPARE$@6	"SPARE$10048$b1"
zimpl	v       7	SPARE$@7	"SPARE$10048$b2"
zimpl	c       1	rmp_00@1	"rmp_002_spare_"	0.0000000000000000e+00
```

A code that cannot fire is a promise the registry should not make, so it is
ledgered rather than shipped and the case was deleted.

**plan1 (19.B10, P-2 and P-3): THE PREMISE MOVED, SO THE RULE LANDED.** AG2b's
first bullet was the tree's rule and not DIP's. DIP decides a column's block from
the ROWS it appears in (`DecompApp::createModels`, reading the `.block` file) and
files every other column master-only; the plan decided it from the id in the
column's NAME and broadcast a column with no id into every block. The two
disagreed on exactly the columns the rule was about (XX-005, XX-021:
xxb5-rowless's `BONUS[s]`, a child id in its name and in no row, was the child's to
the plan and the master's to DIP, and the campaign never ended). plan1 gave the
plan DIP's rule (Z28 as rewritten), and a column carrying a child id with no block
row is now the master's own -- so the set the rule names is no longer empty.

It lands as an **ADVISORY**, not a refusal: the run is right after P-2
(xxb5-rowless `optimal -1.0`), and what is misleading is only the name. It names a
column that is COSTED, carries a child's id as a whole token, and has a coefficient
in no block row; a master-only column with no child id (`extra`, G, `__ObjO`) is
ordinary modeling and is not named. AG2b's `SPARE` adversarial, uncosted and in an
`rmp_*` row only, is the master's own under the new rule and is not named either.
The recorded spec above gives the rule no severity; whether it should ever refuse
is plan1's owner question.

### 4.5 `zimpl.recourse_cost_not_pure_feasibility` is KEPT and pinned as an ABSENCE

Z45 and Z46 are a document-proxy / compiled-model pair, exactly as Z43/Z44 are.
This pass implements Z46's mirror and then measured that it **cannot fire**: Z45 is
a `fail()` in the graph builder (`pf_ProblemGraph_Builder.cpp:1216-1220`), so the
PROJECTION aborts and the deep stage -- which sits after a successful projection --
is never entered:

```
Graph projection failed:
error [boundary.recourse_cost_not_supported] /topology/boundaries/line_m_to_robot_r1: This build composes a price-directed parent over a resource-directed child only with PURE-FEASIBILITY recourse: ...
```

and no `zimpl.` line appears. **The check is kept anyway, on AG1c's own
disposition of `zimpl.staging_failed` and for AG1c's own reason**: the reviewer
holds the mid master's compiled MPS and can read the coefficient, and a reviewer
that dropped the check on the floor would be lying by omission if the text proxy
were ever relaxed. The proxy's only possible false negative would need the
epigraph to carry an objective coefficient without appearing in the objective
statement, which Zimpl cannot produce -- so the code is ledgered `unreachable by
control` rather than claimed.

### 4.6 Every golden and every fixture still passes

The sweep, run over 22 documents with the flag off, the flag on, and
`--no-advisories`:

* **Every one of the 12 fixture documents and 10 goldens has the SAME exit status
  with and without `--deep`** as it had before this pass. Not one is refused by a
  new rule.
* **`STDOUT_IDENTICAL` on every document that passes**, which is AG1c's flag-off
  byte claim re-measured after seven rules and an advisory were added to the
  stage.
* The two `query`-placed documents (`examples/Pf_002` and golden 10) are refused
  before compiling with `placement.deep_requires_explicit`, and `STDOUT_DIFFERS`
  for them is AG1c's own recorded limit for a REFUSED document.

---

### 4.7 Z52 -- THE EPIGRAPH'S FLOOR (bend1, B-2; ruling D6)

The resource master bounds `pf_theta` BELOW by whatever the model authors --
Zimpl's default is 0 -- and theta stands for the SUM of its resource
children's recourse. A floor above that sum binds silently: theta cannot follow
a lower total down, no optimality cut ever bites, and the loop stops at the
master's own argmin (bh2 neg-ben: `optimal -1.0` against -5; xxr5: `optimal 0.0`
against -5). The loop catches the case it can see -- UB below LB is
`benders.negative_gap` (B-1) -- but a floor can bind with a ZERO gap (xxr5), so
the rule belongs to review.

**The arithmetic.** For each master node with resource-directed boundaries whose
compiled epigraph column carries a nonzero objective coefficient:

* the FLOOR is the epigraph column's lower bound, raised by any one-term row on it
  (`subto theta_floor: pf_theta >= 0;` compiles to a row, not a bound) -- the same
  reading `pf_BendersMaster::setup` makes (`authoredThetaFloor`);
* the PROVABLE floor is the sum over the node's resource children of a lower
  bound on each child's objective from its compiled model's COLUMN BOUNDS alone:
  the objective constant plus, per objective column, `min(c*lb, c*ub)`, each
  term at the bound its cost's sign takes it to. Both sums -- of a child's
  products and of the children's floors -- are formed exactly and taken at or
  below, the resource master's own rule (`pf_ObjectiveFloor.h`): 1e16, -1 and
  -1e16 sum to -1, where a sum rounded at each step reads 0. A
  negative coefficient on a column unbounded above (or a positive one on a column
  unbounded below) makes it -infinity: "none", naming the child and the column.
  A resource MID child is read through its master's compiled model, whose
  objective carries its own epigraph at its own floor;
* a finite floor is ACCEPTED iff `floor <= provable` (to 1e-9 relative). The
  common case -- every child's costs nonnegative over nonnegative columns, floor
  0 -- is accepted by that arithmetic alone;
* a FREE theta is REFUSED: the loop's first master is then unbounded and the
  loop ends `Unbounded` at round 1 (`pf_BendersMaster::run`, SP-F1; xxr5's
  README measured it) -- published as `unknown`, since an unbounded cut master
  proves nothing about the problem -- so the message names the provable floor
  to write;
* a master whose epigraph costs nothing (Z46's pure-feasibility mid under a
  price parent) is skipped: its floor cannot move its objective.

Rows are not read, so the provable floor is weaker than the recourse's true
minimum; a model whose negative-cost columns are bounded only by rows is refused
until the columns carry the bound (bh2 neg-ben-free: `a_cap` bounds `xa1 + xa2`,
the columns are unbounded; neg-ben-bounded adds `<= 5` and is accepted at
`-45 >= -1000`).

**The message** names the column, the node, the floor, the provable floor (or
`none: an unbounded negative direction in '<child>' (column <name>)`), which
failure follows (a wrong `optimal` or `benders.negative_gap`; `unbounded` for a
free theta) and the fix: `give pf_theta the lower bound <provable>` (`var
pf_theta real >= <provable>;`, and the same in any one-term row on it), or, with
no provable floor, bound the children's negative-cost columns first.

**Where it runs.** At `pf_App --dry-run --deep` only (and so at `--agree`'s
monolith run, which is a `--deep` dry run: a refused document has no monolith,
`agree=skip`). The resource-path review does not run at submission, so a
document that reaches the loop unreviewed is B-1's: the loop ends `error` with
`benders.negative_gap` when the floor makes UB fall below LB, and a floor that
binds with a zero gap (xxr5) is not visible to the loop at all.

**Its runtime twin (bend2, C-6, XX-002's runtime half).** The loop now proves the
floor too. Every resource child stamps its cut payload with its provable floor --
the same arithmetic, read off its model before the round's allocation is fixed
(`pf_ModelObjectiveFloor` in `pf_BendersCuts`; `pf_DeepCheck` links no Osi and
the cut layer no MPS reader, so the rule stands in two places, pinned by
`pf_DeepCheck_Tests` `testTheThetaFloorArithmetic` and `pf_BendersCuts_Tests`
`testRecourseFloorIsZ52sArithmetic` on the same leaves) -- and a resource mid
reports its master's compiled model's floor. At the first round in which every
child answered, the master compares the authored floor with the sum at Z52's
slack and ends a campaign it cannot prove with `benders.theta_floor_unproven`
(exit 9), naming both. So an unreviewed submission is caught as the review
would catch it: xxr5 is `error` at round 1 (was `optimal 0.0`), neg-ben is
`error` at round 1 (before B-1's guard would fire at round 2). Where the two
differ: the loop cannot see a child's floor it was not sent (an unknown floor
ends nothing), and it does not refuse a free theta (the first master is then
unbounded, SP-F1; the envelope says `unknown`) -- the review still does both.

### 4.8 review1 -- Z53, THE STAGING RULES, AND EVERY ID (queue row 19.B09); amended by review1b

**Z53** (`benders.root_epigraph_uncosted`, `--deep`) refuses a resource ROOT
master whose compiled objective gives the epigraph a coefficient of zero (or
none), or a negative one, naming the sign. The loop's upper bound is the
master's cost plus that coefficient times the children's recourse, so without
it every recourse cost is dropped: bh2 notheta-ben ran `optimal 2.0` for 42 and
the assembler, weighting the children by the same 0, agreed. A MID is never read
by Z53 -- Z46's pure-feasibility mid under a price parent costs its epigraph at
zero by rule, and a mid's cases are the RMP manager's. Because the deep review
does not run at submission (ruling D-B), the ROOT master refuses the same shape
itself at round 1, before any master solve (`pf_BendersConfig::isRoot`, filled
by `buildBendersConfig()` from the mid identity), with the same code as ONE
service error: notheta-ben now ends `error`, exit 9.

**THE STAGING RULES are not deep rules.** Checks whose evidence is the
document's model and data sources run on EVERY submission, EVERY dry run and
(review1b, W-5) EVERY `--update`'s definition (`pf_Submit_Flow::runStagingRules`),
before anything is published or delivered, in the codec's line form and exit 4:
**Z54** `zimpl.second_objective` (a compile unit carries two objective
statements and Zimpl keeps the LAST; twoobj-dw), **Z55**
`data.precision_exceeds_mps` (a literal with more than six significant digits,
which the MPS writer's `%12g` rounds; xxv1-float) and (review1b) **Z56**
`zimpl.maximize_unsupported` (below). Z55 reads the literals AS WRITTEN, the
fallback design: the in-process bridge writes no LP form, so a computed
coefficient (`1/3`) is outside it.

**THE STAGING PASS IS TEXT ONLY (review1b, W-1; review1 Q9).** review1 read Z54's
evidence off a compile of every unit AT THE CLIENT: every submission and every
dry run projected the graph, round-tripped it, built the plan and compiled each
unit (12 ms to 46 ms on the tree's largest documents, and `ovrGraph_tmp.g/.gmap`
left in the submitter's cwd). A submission compiles nothing at the client, so
the staging pass now reads text and nothing else: no projection, no round trip,
no plan, no compile, no stream sink. Z54 has TWO HOMES:

* **At staging** (every submission, dry run and update): the objective
  statements -- `minimize` or `maximize` at a statement's start, an identifier,
  `:`, with comments and strings blanked -- are counted over the FILES A COMPILE
  UNIT CARRIES, mirrored from `pf_StagingPlan::build()`: a master's own source
  and its `include`s resolved by the name a master receives a template under
  (bare file name, or `<modelId>.zpl` inline), transitively; a price leaf's
  master stub (`stubSourceOf`: includes and constraint regions removed, the
  objective kept) and its own source; a resource leaf's own source; no unit for
  a mid's sub-half. More than one statement refuses the unit at the model that
  carries the second, naming every statement (file, line, statement) and the
  unit; an include that resolves to nothing is skipped (the deep review's
  compile reports it). On review1's census of 133 documents the text rule
  refuses exactly the set Warning 223 refused: {twoobj-dw}, three units.
* **At `--deep`**: the deep check reads the seam's warning lines after the
  compile it already performs and refuses `zimpl.second_objective` quoting
  Warning 223, so a shape the text cannot see (an objective a macro builds) is
  still caught where the compile is. `--deep` runs after the staging rules, so
  on twoobj-dw the staging line is what prints.

**EVERY ID (V-9, XX-043).** The resource path's rules -- the two symbol rules,
Z44, Z46 and Z52 -- used to read `explicitServiceIds[0]` of each binding. A
binding hosted by several services stages one unit per id, each narrowed to its
own id (Z16), so the ids can compile DIFFERENT models (bh2 two-ids-ben: 20058's
declares an integer column, 20048's does not), and each id is its own Benders
child at run time. The review therefore depended on the ids' ORDER: `[20048,
20058]` passed and `[20058, 20048]` was refused. Every rule now visits every id
(Z52's provable floor sums the floors of every child id), with its message and
code unchanged; `pf_DeepCheck_Tests` `testTheReviewReadsEveryId` pins both
orders to the same refusal.

**LANDED BY review1b** (review1 reverted both; its Q1 and Q2 ruled):
**Z56** `zimpl.maximize_unsupported` (D2) -- a `maximize` statement in any
model is refused at staging at `/resources/models/<id>/source`; the eight
`deep_adversarial` masters that maximized now minimize, their defects and
expected codes unchanged, and `deep_adversarial/maximize_master` pins the
refusal. And `engine.master_relaxation` (XX-004): on EVERY resource master,
root or mid, an Optimal LP-arm solve with an integer column fractional beyond
1e-6 is `MasterVerdict::Relaxation` and the campaign ends `error` with ONE
service error naming the engine, the round, the column and its value (exit 9;
xx_d1_clp_master_relax, `optimal 37.999...` before, `round 3 ... column=y2;
value=0.5` now); `pf_BendersCertificate` T3's premise now expects that error.
At `--deep` it is an ADVISORY, not a refusal: a `clp` resource master whose
compiled model declares integer columns prints `advisory
[engine.master_relaxation]` at `.../resourceMaster/solver/engine`, exit
unchanged -- an integral relaxation IS the integer optimum (the ladder's
clp-master rows d2-ben-clp-clp, d3-boben-clp-clp and d3-dwben-clp-highs still
PASS), and only the run can know which it gets.

**review1c (the id scheme; B87, plan1 Q4).** **Z55 NEVER COUNTS A SERVICE ID.**
The literal scan read an unquoted number in a data file as data, so a
`per_service_id` collection listing ids of seven or more digits was refused
although the document is legal (bigid-dw, `data.precision_exceeds_mps` naming
1234567, exit 4). The id column of a `per_service_id` collection -- the first
field of each line -- is exempt now (`literalsBeyondMpsPrecision(text,
perServiceIdCollection)`; the staging passes the resource's distribution); its
other fields, every model literal and every other data file are scanned as
before (xxv1-float still refused). bigid-dw and hugeid-dw (ids 9007199254740993
and 9007199254740995, above 2^53) run to `optimal 5.0 agree=yes`. **Z57**
`zimpl.column_spans_two_blocks` (`--deep`, the table above) refuses a column in
the rows of two children's blocks: twoblocks-dw, whose monolith is 3.0 and whose
run ended `infeasible` (objective 1e+80) before the rule; on the 140-document
sweep it names nothing else.

**review1d (the interim guards and the runtime twins; review1c Q1, Q2, Q4, Q5,
Q6).** **THE SILENT-DEFECT RULES GET RUNTIME TWINS.** The deep review stays
opt-in, so a submission that would solve a different problem from its model is
refused where the evidence exists at run time: the RMP's block plan, at setup.
`pf_BlockPlan::generate`'s refusal overload (the RMP's call) refuses **Z57**
`zimpl.column_spans_two_blocks` (a column in the rows of two blocks: the plan's
own `abbrVar_2_blks`) and **G1** `zimpl.row_spans_two_children` (a non-`rmp` row
carrying a second child id as a whole token, found in the row scan), with the
deep review's codes and the column or row and both blocks' service ids in the
detail. The four-output overload -- the deep review's call -- runs neither, so
`--deep` reports each defect once, under its own rule (twoblocks-dw and
rule_row_spans_two_children print exactly what they printed at f229a4c). The RMP
puts the refusal on PF_SERVICE_STATUS, correlated, category `validation`, scope
its own provenance path; at a root that is `overall`, which the application's
results collector reads as the rejection of its submission, so the client prints
the code and exits 9 within seconds with the record in `results.json`
`serviceErrors` -- twoblocks-dw from `infeasible`, 1e+80, exit 2 to that
refusal in 2 s; the corpus fixture rule_row_spans_two_children, which ran to
`optimal 6.0` because its defective row is redundant, is refused the same way.
**No envelope is published from setup** (env1, 19.B15), and a plan failure that
is not a twin (a row naming no child) keeps XX-020's shape: no envelope, exit 3
after the results window. **Z30** `zimpl.objective_leaks_sibling_columns` has no
twin: it needs every service id in the document, which neither the plan (its
own children's ids) nor a leaf (its narrowed collection) holds -- the declared id
set is IDS-1's (19.C6b). Beside the twins, the staging refuses a model or data
line that is exactly a graph-map marker (`source.reserved_line`) and the codec a
source file name with whitespace or a comma (`resource.file_name_invalid`), an
id above 2^63-1 (`placement.service_id_out_of_range`) and a `per_service_id`
line that is not a single unsigned integer (`data.per_service_id_content`);
none is a reviewer rule, and all four run on every submission, dry run and
update.

## 5. THE COVERAGE ADVISORY

**Owner ruling A18**: refuse only UNSUPPORTED shapes -- the ratchet's four, where
the runtime lacks the code path. Everything EXECUTABLE but UNPROVEN is LABELED.

`coverage.unproven_shape` is informational in the strongest sense the tree
supports: it is emitted at the report's non-error severity, it **never changes
rc**, it never appears without `--deep`, the codec never sees it, and `pf spec
import` and `pf run` never read it. There is nothing to agree to and nothing to
gate.

### 5.1 NO NEW SEVERITY WAS ADDED, and that was a probe rather than a preference

The pass grant permitted an additive severity **only if** the report lacked a
non-error one. It does not: `pf_ProblemInput_Report` already carries
`pf_ProblemInput_DiagnosticLevel::Warning`, which `errorCount()` and `ok()` both
exclude (`pf_ProblemInput.cpp:4552-4570`). So `pf_ProblemInput.h/.cpp` are
**untouched**, and an agent tells an advisory apart by two machine-readable
fields: the level (`warning`, never `error`) and the CODE FAMILY -- everything
under `coverage.` is informational by construction.

close2a (review1 Q5, 2026-10-25): coverage.unproven_shape now prints at the Advisory level (advisory [coverage.unproven_shape] ...); this section records AG2b's choice of Warning, kept as written.

### 5.2 The table, and the four dimensions

`tests/e2e/coverage.tsv` carries one row per PROVEN combination, with columns for
depth, shape, engine triples and placement form. Every row was DERIVED from the
document the named lane submits, not asserted. The binary reads an identical set
of rows compiled into `pf_DeepCheck.cpp`, because a shipped `pf_App` must not
depend on a path inside a source tree; the two were proved field-for-field
identical this pass.

**THE MATCH IS PER DIMENSION, not per row.** A document whose depth, shape,
engines and placement are each proven somewhere is a NEW COMBINATION of proven
parts, and calling that unproven would fire on almost every valid document and
teach a reader to ignore the code. What is worth saying is that a DIMENSION has
never been run. The item names the dimension, the nearest proven row, and -- for
an engine -- which engines ARE proven at that role and level.

### 5.3 What it actually says, on the corpus

Three of the ten goldens raise an advisory, and every one is an engine triple:

```
warning [coverage.unproven_shape] /topology/nodes/leaf_l/services/priceSubproblem/solver/engine: engine clp@priceSubproblem@1 is EXECUTABLE and UNPROVEN: no lane in tests/tools/lanes.txt and no golden run through tests/e2e/run_document.sh has run this engine at this role and this level. Proven at this role and level: highs, symphony. This is INFORMATIONAL and changes no exit status -- run the document through tests/e2e/run_document.sh to prove it, then add its row to tests/e2e/coverage.tsv.
```

| Golden | Advisories | The dimension |
|---|---|---|
| 6 `natural_language/mixed` | 1 | `clp@priceSubproblem@1` |
| 9 `natural_language/flat_dw_engines` | 2 | `clp@priceSubproblem@1`, `cbc@priceSubproblem@1` |
| 7 `legacy_zimpl/flat_dw` | 2 | `cbc@priceSubproblem@1` at both routes |

Every other fixture and golden yields **no advisory at all**, because their
combinations are covered by construction.

### 5.4 One conservative row, recorded rather than quietly added

`clp` at a `priceSubproblem` IS exercised -- by
`tests/fixtures/pfe001/Pf_eclp_relaxed.problem.json`. But that document is
**composed at runtime inside the GATED `cuopt-smoke` lane**
(`run_engines.sh:1518-1543`), which is not one of `lanes.txt`'s 60 (close1, B34: 32 when this was written) and needs a
GPU-capable machine to reach. A reader on a CPU-only machine has not proven it, so
the row is deliberately absent and the advisory stands. This is stated here and in
the table's own header rather than resolved silently, because the alternative --
crediting a gated lane -- would make the advisory silent about something most
readers cannot verify.

### 5.5 The user experience, as ruled

* **NO PROMPT AND NO GATE.** An advisory never changes rc, never appears without
  `--deep`, and is never read by `pf spec import` or `pf run`.
* **`--no-advisories` suppresses `coverage.*` items and nothing else.** It exists
  on `pf_App --dry-run --deep` and on `pf spec validate --deep`, following AG1c's
  `--deep` pattern exactly: one argument, one usage line, `args.emplace` only when
  the flag was given, and one conditional `push_back` in the conductor -- so the
  **absent-flag argv is byte-identical** to what that verb has always exec'd.
  **ERRORS ARE NEVER SUPPRESSIBLE**: the flag reaches only the advisory half of
  `pf_DeepCheck::run` and is tested nowhere above it.
* **No environment variable turns advisories off globally.**
* **It carries a machine-readable non-error severity**, so an agent distinguishes
  it by field rather than by prose.
* **IT SHRINKS BY ITSELF.** `run_document.sh` on a clean end-to-end run PRINTS the
  coverage row the document proved and how to add it; it does NOT rewrite the
  tracked table on its own, and `--record-coverage` appends the row. A proven row
  removes the advisory for everyone.

### 5.6 The three proofs

| Proof | Result |
|---|---|
| **(i)** every fixture and golden yields NO advisory except those whose combination is not in the table | 19 of 22 documents: zero advisories. The three exceptions are goldens 6, 9 and 7, and every one is an ENGINE dimension -- recorded in s5.3 with the triple named |
| **(ii)** a four-level document is refused as UNSUPPORTED *before* deep -- A18's other half | see s5.7 |
| **(iii)** a three-level document with an engine at a level no lane uses gives `--deep` rc=0 with one advisory naming it | `coverage_unproven_engine_level`: pf003m's nested topology with `highs` at the two DEEPEST leaves. **rc=0, two `warning [coverage.unproven_shape]` items**, one per binding, at `/topology/nodes/<n>/services/priceSubproblem/solver/engine`. Pinned in `pf_DeepInventory` with `~` marking the expectation ADVISORY and rc=0 REQUIRED |
| **the flag** | `coverage_no_advisories`: the same document with `--no-advisories`. **rc=0, and `coverage.unproven_shape` absent**, pinned as a negative expectation |

### 5.7 Proof (ii), and it is a partial result stated as one

A four-level topology is refused by the CODEC before `--deep` is entered, which is
A18's other half: the depth bound lives in the codec's options
(`topology.depth_limit`) and a document exceeding it never reaches the reviewer, so
the advisory is never the thing that speaks about an unsupported depth. **What this
pass did not do is author that document and quote the refusal**, and it is
recorded as follow-up F-AG2b-4 rather than claimed. The advisory's own depth
dimension is exercised by proof (iii)'s document, whose depth 3 IS proven and
therefore correctly silent.

**BH3-D UPDATE, and it is the second correction this section has taken.** Section
8.2 already refuted the "refused by the codec" half. What remained true until
BH3-D was that depth 4 was UNPROVEN in the strongest sense -- not merely unrun,
but unrunnable: a depth >= 4 price topology HUNG, because a mid refused the
all-zero reduced-cost vector its parent sent it (BH-S finding S-003) and the run
waited out `PF_SUBPROB_REPLY_TIMEOUT_SECONDS`. It now runs. `d4-dwdw-symphony`,
`d4-dwdw-highs`, `d4-dwdw-mixedleaf`, `probe-d4-narrow-bottom` and all three
`d5-dwdw-*` reach their hand-enumerated optima in seconds. The advisory's
sentence "no golden run ... has run a topology this deep" is therefore now a
statement about `coverage.tsv` rather than about the runtime, which is what an
advisory of that name should always have been.

---

## 6. What this pass does NOT claim

* **It does not decide which side of goldens 3, 4 and 6 is wrong.** It measured
  three disagreements, quoted the runtime's own words for each, and touched no
  golden. That is the review's decision.
* **Golden 9's run is reported as measured or not at all.** See s3 -- its row is
  in the table only if it passed.
* **No `coverage.tsv` guard is automated.** The tracked table and the compiled
  table were proved identical by measurement this pass; nothing stops them
  drifting tomorrow. Follow-up F-AG2b-3.
* **`zimpl.recourse_cost_not_pure_feasibility` has never fired**, and is ledgered
  `unreachable by control` on that measurement rather than presented as a shipped
  refusal.
* **The four-level codec refusal was not authored.** Follow-up F-AG2b-4.
* **No schema byte, no `pf_BlockPlan` byte, no golden byte, no lane-script byte
  outside this pass's two new files, and no committed snapshot byte was touched.**

---

## 7. Follow-ups

1. **F-AG2b-1 -- goldens 3, 4 and 6.** Three measured disagreements with hand
   oracles, each with the runtime's own diagnostic quoted in s3.2. The instrument
   to re-measure any repair is one command.
2. **F-AG2b-2 -- `clp` and `cbc` at a price subproblem.** The advisory names them
   and golden 6's failing leaf is one of them. Running golden 7 or 9 through the
   lane successfully would retire both dimensions at once.
3. **F-AG2b-3 -- the `coverage.tsv` drift guard.** The tracked table and the
   compiled one agree today by measurement and by nothing else.
4. **F-AG2b-4 -- the four-level codec refusal**, proof (ii)'s document, not
   authored.
5. **F-AG2b-5 -- G4 and `zimpl.column_unblocked`.** Both declined on measurements
   recorded in s4.4. G4 becomes decidable if the reviewer is ever given the
   evaluated index sets rather than the text; `zimpl.column_unblocked` became
   decidable when plan1 gave the block plan DIP's row rule, and landed as an
   advisory (s4.4).
6. **The remaining G rows** -- G5 to G11 and the codec-decidable decisions -- are
   AG2b2's, with the Zimpl feature matrix, the capability field and the four
   ratchet refusals' messages.

---

## 8. ADDENDUM (pass AG2b2) -- six rules in the codec, one refutation, one guard

### 8.1 SIX of the G-rows landed in the CODEC, and A15's condition is why

AG2b landed seven rules and every one of them needed a COMPILED artifact, so none
could be codec-eligible. The rows left over are different in kind: five are
decidable from the DOCUMENT and two from the MODEL TEXT. Plan decision A15 says
such a rule lands in the codec only if every fixture and every golden already
satisfies it, so each was MEASURED FIRST -- 59 documents, 73 master model
bindings resolved the way a lane resolves them, and all 130 `.zpl` files in the
tree:

| Row | Code | Violations found | Landed |
|---|---|---|---|
| G5 / Z34 | `zimpl.mid_missing_inner_subprob_ids` | 0 of 11 price-master mids | **codec** |
| G6 / Z18 | `zimpl.data_unreachable` | 0 | **codec** |
| G7 / Z10 | `zimpl.include_first_line` | 0 | **codec** |
| G8 / Z11 | `zimpl.include_line` | 0 | **codec** |
| G9 / Z12 | `zimpl.include_unresolved` | **1** | **NOT landed -- deep-only** |
| G10 / Z39 | `coupling.symbol_unserializable` | 0 | **codec** |
| G11 / Z35-Z41 | `coupling.epigraph_only_boundary` | 0 | **codec** |

**G9 IS THE ONE THAT DID NOT LAND, AND THE MEASUREMENT IS WHY.**
`tests/fixtures/deep_adversarial/include_unresolved_master` violates it BY
CONSTRUCTION and pins `zimpl.compile_failed` `cause=include_unresolved` at
`--deep`; the pack's `a09` pins the same thing. Landing G9 in the codec would
refuse both documents ABOVE the deep stage and retire two pins, which this pass's
grant does not cover. So G9 stays deep-only and is ledgered so -- the same
disposition AG2a reached, for the same reason, now with the second measurement
behind it.

**G11 had no proposed code**; AG0 left it as "AG2 decides whether this is a
schema-shaped rule". It is: the codec sees the paradigm, the coupling mode and
every declaration's key at once. The spelling adopted is
`coupling.epigraph_only_boundary`, and its pointer is the declarations ARRAY
rather than one declaration, because the defect is the array's content as a whole.

**One false positive was caught by the sweep and not by review.** G5's first
draft collected the MID'S OWN SUB HALF's `dataRefs` alongside its children's, and
refused `pf003m` for a file it does have. Z18 is the rule it had wrong: a master's
files are declared on its CHILDREN's bindings. The map also holds a SET of
distributions per bare name now, because `subprobs.data` legitimately arrives
twice with two distributions and a first-wins insert made the answer depend on
map order.

**Every one of the 60 documents still exits as it did with the flag off**, and not
one is refused by a new rule.

### 8.2 PROOF (ii) IS REFUTED, and that is this addendum's most important line

Section 5.7 recorded proof (ii) as a partial result: "A four-level topology is
refused by the CODEC before `--deep` is entered ... the depth bound lives in the
codec's options (`topology.depth_limit`)", with the document itself unwritten
(F-AG2b-4). **The document has now been written and the claim is false.**

```
$ build/pf_App --problem <four-level document> --source-root <root> --dry-run
rc=0                                      <-- the codec ACCEPTS a fourth level

$ build/pf_App ... --dry-run --deep
rc=0
warning [coverage.unproven_shape] /topology: depth=4 levels is EXECUTABLE and
UNPROVEN: no lane in tests/tools/lanes.txt and no golden run through
tests/e2e/run_document.sh has run a topology this deep. ...
```

`topology.depth_limit` is bounded by `pf_ProblemInput_Options::maxTopologyDepth`,
which is **64** (`pf_ProblemInput.h:741`) and which `pf_App` never lowers. A
fourth level is not a refusal in this build at all: **the ADVISORY is what speaks
about depth 4, and it calls the depth EXECUTABLE and UNPROVEN** -- which is ruling
A18's other category, not the one section 5.7 assigned it to.

So A18's two halves are not "refuse deep shapes, label unproven ones". They are:
the ratchet's REFUSALS are about paradigm, binding and shape, and DEPTH is not one
of them. The case is pinned as `depth_four_level_advisory`, with the advisory at
`/topology`, rc=0 REQUIRED, and `topology.depth_limit` pinned as an ABSENCE so
that a later pass adding a depth ratchet sees the change here. Section 5.7 stands
as written and is corrected by this section rather than edited.

**BH3-D: THE ADVISORY'S WORD "EXECUTABLE" IS NOW LITERALLY TRUE, AND IT WAS NOT
WHEN THIS SECTION WAS WRITTEN.** The claim depth=4 is EXECUTABLE was made from
the codec's side -- nothing REFUSES it -- and that was the honest limit of what
this pass could check, because no lane ran one. BH-S then ran fifty-four of them
and found that a depth >= 4 price topology hung: the mid refused the all-zero
reduced-cost vector its parent sends it whenever a coupling row carries no dual
(S-003), and the monolith oracle re-namespaced the level-2 interface so
`--agree` could not have caught it either (S-002). BH3-D fixed both. The
advisory said the right word for the wrong reason and is now saying it for the
right one. **BH3-S012 then split depth 6 in two:** the DW-over-Benders family
(`d6-dwben-cbc-clp`, `d6-dwben-highs-highs`) is CERTIFIED -- it was never a
depth or a runtime limit, but a QoS composition on every request/reply writer
(KEEP_ALL + TRANSIENT_LOCAL + `max_samples_per_instance` = 64) that made 64 a
lifetime write budget per master-child instance, so the 65th exchange failed
`RETCODE_TIMEOUT`; with KEEP_LAST(16) both configs match their hand oracles in
seconds. The three depth-6 DW-over-DW configs stopped hanging under the same
edit -- measured at HEAD, their hang was the PRICING twin of the identical
composition, failing `RETCODE_TIMEOUT` on the REDUCED_COSTS writer at the same
per-instance boundary -- and all three now match their hand oracles. That is
recorded as an observation, NOT as certification of the family: every run still
logs its fractional-root refusals and the branching item is untouched (see
`docs/authoring/codes.md`).

The document took two attempts, and the first one is worth recording: it reused
one master model at three levels and `--deep` refused it with
`zimpl.objective_leaks_sibling_columns`, because a level's columns then carried a
sibling's service id. **The AG2b rule caught the AG2b2 fixture**, which is the
strongest evidence in either pass that G2 does what it says.

### 8.3 The `coverage.tsv` drift guard, and it found drift on its first run

F-AG2b-3 is closed. `pf_DeepCheck_Tests` now reads `tests/e2e/coverage.tsv` --
finding the repo root from its own `__FILE__`, so no CMake definition and no
working directory is involved -- and compares it FIELD FOR FIELD and IN ORDER
against `pf_DeepCheck::coverageTable()`. The lane column is compared too, because
it is the evidence for the row.

It earned its place immediately: `--record-coverage` appended this pass's new row
to the tracked file, and the very next run of the target said

```
pf_DeepCheck_Tests FAILED: the tracked table and the compiled one have the same
row count (tracked 10, compiled 9)
```

which is exactly the drift AG2b said nothing was stopping. The compiled table now
carries the same row and the target is green at 88 checks.

The new row is the `foreign_aml` golden's: depth 2, `resource_directed:benders`,
`cbc@resourceMaster@0,clp@resourceSubproblem@1,highs@resourceSubproblem@1`,
explicit -- a new engine SET on a proven shape.

### 8.4 The advisory's own record, re-measured

The two triples the advisory named on goldens 6, 7 and 9 -- `clp@priceSubproblem@1`
and `cbc@priceSubproblem@1` -- were run. **Neither answers.** Section 3.3 called
that "the strongest evidence in this pass that the advisory is measuring something
real"; it is now measured on three documents rather than inferred from one, and the
pack's shape menu no longer lists either engine at that role. **The advisory did
not merely restate the table: it predicted six failures before any of them ran.**

### 8.5 What this addendum does NOT claim

* **It does not claim G9 is undecidable.** It is decidable and it is measured; what
  it lacks is a grant to move two existing pins.
* **It does not claim the four-level document EXECUTES.** It passes the codec and
  the reviewer. No lane has run it, which is exactly what the advisory says.
* **No schema byte, no `pf_BlockPlan` byte, and no existing fixture, assert or
  lane script outside `tests/tools/deep_inventory.sh`'s data-driven extension.**
