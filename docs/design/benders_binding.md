# The resource-directed (Benders) binding

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

`paradigm: resource_directed`, `binding: benders`. This memo records what N5a
and N5b built, the rulings behind it, and -- explicitly -- what is still not
built.

**Read section 7 before reading anything else as a claim about running
behavior.** Nothing here should be read as a statement about a live
constellation unless it names the unit target or lane that proves it.

**N5b is the pass in which this binding began to EXECUTE.** N5a proved the
mathematics against hand computation and left the loop standalone; N5b wired it
into the two services and ran it over a real constellation. The evidence is
`tests/e2e/run_resource.sh` (scenario `pf004b`): a three-node robot cell that
reaches the independently solved oracle of **40.0** with both cut families
firing, three consecutive runs byte-identical.

Companion memos:

* `docs/design/benders_cut_algebra.md` -- the convention, both cut families
  derived, and the hand-computed 2x2 the arithmetic is checked against.
* `docs/design/resource_machine_rows.md` -- the ten appended CSV rows, the
  mirror map, and the row-by-row collision check.

---

## 1. Why the master lives outside DIP (ruling D9)

DIP's `DecompApp` is a column-generation framework. Its `solveRelaxed()` asks a
block for a COLUMN and its master is a restricted master over columns, grown by
COLUMNS. A Benders master is a different object: an LP or MIP over the linking
variables plus an epigraph variable, grown by ROWS.

Projecting one onto the other means either telling DIP that a cut is a column
-- it is not; a column is a proposal the master may decline, a cut is a
constraint it must adopt or abandon correctness -- or reimplementing DIP's
master inside it. So `pf_BendersMaster` is its own loop, and the price path's
pricing arithmetic in `pf_DecompApp` is UNTOUCHED by this pass (R6). Nothing in
the resource path reuses it, which is what makes that untouchability cheap
rather than a constraint worked around.

---

## 2. The loop

```
setup:   load the master model; locate pf_theta; refuse if absent
repeat:
    (round boundary -- cmd_PAUSE takes effect HERE)
    solve the master                        -> LB = master objective
    read the linking values
    per child: build the allocation restricted to THAT child's coupling names
    arm the response table, publish RESOURCE_ALLOCATION
    collect RESOURCE_RESPONSE under PF_SUBPROB_REPLY_TIMEOUT_SECONDS
    install feasibility cuts individually
    install ONE aggregated optimality cut, if every child answered feasibly
    UB = (master objective - c_theta * theta) + c_theta * sum of recourse costs
until   nothing was installed AND UB - LB <= execution.convergenceTolerance
        (or an iteration/time limit fires, or cmd_HALT arrives)
```

**The recourse cost the upper bound adds is the cost the child's point
attains.** A feasible answer carries two costs: the ROW's (the payload's
`recourseCost`: the value the row takes at the allocation, which the loop holds
`pf_theta` against) and the one beside the reply (`qualityMetric`). For a leaf
they are one number. A child that is itself a resource master certifies with
its LOWER bound as the row's cost and sends its own INCUMBENT's objective beside
the reply (`pf_BendersCertifiedCost`); the two differ by that master's own gap,
its epigraph's weight times at most the convergence tolerance. The parent's
upper bound adds the reply's cost wherever it stands above the row's by more
than arithmetic noise (`pf_AnswerCostForIncumbent`), so the incumbent a parent
publishes is a cost a point attains; its loop's test on `pf_theta` reads the
rows' costs as before, and what the incumbent then stands above the bound by is
worded by the envelope's gap rule.

### 2.1 The single-cut aggregation, which is a CORRECTNESS rule

The master carries ONE epigraph variable, `pf_theta`, standing for the TOTAL
recourse cost of all children. Installing each child's optimality cut as its own
row would make theta bound only the LARGEST child's cost -- every such row reads
"theta >= my cost", and a set of them is satisfied by the maximum, not the sum.
The master would then converge to `c'y + max_k z_k(y)`, report it as optimal,
and be wrong by exactly the other children's costs.

So a round's optimality cuts are SUMMED into one row before installation:

```
    theta + sum_k (u_k'B_k) . y   >=   sum_k u_k'b_k
```

valid because each summand is valid and theta stands for the sum. It is added
only when EVERY child answered, every one was feasible and every one gave its
term (`pf_AggregateRowStands`): a missing or infeasible child contributes no
bound, a child that answered feasible with no row has a cost in the sum and no
term in the row, and summing what is left would understate the total and let
the loop stop early on a bound nothing supports.

**Feasibility cuts are NOT aggregated.** Each is a statement about one child's
own recourse, carries no theta term, and is strictly stronger installed
separately.

This was found by running the loop, not by reading it: the first implementation
installed per-child optimality rows and `pf_BendersMaster_Tests` did not reach
40. Recorded here because it is the single easiest way to get a Benders master
confidently wrong.

### 2.2 The bounds, and when an upper bound exists at all

* **LB** is the master objective. Theta underestimates the recourse until the
  optimality cuts catch up, so the master is a relaxation and its objective is
  a valid lower bound at every round.
* **UB** is `(master objective - c_theta * theta) + c_theta * sum of recourse
  costs`, and it is formed ONLY when every child answered, every one was
  feasible, and replacing theta by that cost respects the master's epigraph
  ceiling and every row that limits an increase in theta. A feasible child
  response alone does not prove an allocation admissible under a recourse-cost
  ceiling. An unanswered child also leaves the allocation's cost unknown.
  Forming an incumbent from either would report an upper bound nothing
  supports.
* **c_theta** is pf_theta's objective coefficient in the solve that produced
  the round (HUNT-U, AO-007; `pf_BendersIncumbent()` in pf_BendersMaster.h).
  The master minimizes `c'y + c_theta * theta` with theta bounded below by the
  UNWEIGHTED recourse, so it is a relaxation of `min c'y + c_theta * Q(y)`, and
  the upper bound is that problem's cost at the round's allocation. At
  `c_theta = 1.0` -- every root document in the tree -- this is the formula
  above it replaced, bit for bit. At a mid, `injectObjective()` leaves theta a
  zero cost (the pure-feasibility rule), and UB is the priced objective alone.
  Before HUNT-U the UB subtracted theta itself, and at `c_theta = 2` the loop
  closed on a NEGATIVE gap and reported `optimal` at the wrong objective
  (pf_BendersMaster_Tests: 44 against an enumerated 77). The monolith assembler
  agrees with this formula: it weights a root's Benders children by the same
  authored `c_theta` (TIDY-2, B66; `monolith_oracle.md` rule (b)).

Convergence requires BOTH halves -- a round that installed nothing anywhere AND
a closed gap. "No cut" alone can mean every child was merely satisfied at a
point the master has not yet costed. A round that installs nothing while the
gap is still open is reported as a STALL (`feasible`, not `optimal`) with a
diagnostic, because nothing in the next round would differ.

### 2.3 Status honesty

`pf_SolveStatus` is reported for what actually happened: `optimal` only when the
bounds closed with nothing left to add; `iteration_limit` / `time_limit` when a
limit fired; `infeasible` when the accumulated feasibility cuts excluded every
allocation (a real, final answer about the problem, not a failure of the loop);
`halted` when `cmd_HALT` arrived; `feasible` for the stall above. Asserted in
`tests/unit/pf_BendersMaster_Tests.cpp`.

---

## 3. The cut algebra, in one line

Subproblem rows are put in `>=` form, `z(y) = min d'x s.t. Ax >= b - By`, and
BOTH families come out as

```
    (multiplier . B) . y  >=  multiplier . b
```

with the optimality family additionally carrying `pf_theta` at `+1`. The
multiplier is a Farkas ray for the feasibility family and the row duals for the
optimality family. One shared core computes both, so they cannot drift apart in
sign.

**The worked 2x2** is in `benders_cut_algebra.md` section 2 and is asserted to
1e-9 in `tests/unit/pf_BendersCuts_Tests.cpp`:

| | result | why it discriminates |
|---|---|---|
| feasibility cut at `y = (0,0)` | `2 y1 + 1 y2 >= 2` | must CUT OFF `(0,0)` and ADMIT `(1,1)`; negating the coefficients reverses both at once |
| optimality cut at `y = (1,1)` | `theta + 6 y1 + 5 y2 >= 27`, recourse `16` | `6 != 5` so a transposition fails; `27 != 16` so confusing rhs with recourse cost fails |

The solver's ray and dual ORIENTATION is measured against those same numbers
rather than assumed -- it is the one thing no derivation settles.

---

## 4. Substitute is INVALID for a resource child

`pf_PolicyIsValidForResourceChild()` is the single place this rule lives, so the
validator and the runtime assert the same thing rather than two things that
agree today.

Substitute is honest on the price path because there IS a local surrogate: an
unanswered block can be priced by DIP's internal CBC fallback, a fair
approximation for replicated data, and it is recorded as a degradation either
way (ruling P3).

There is no surrogate for a CUT. The master holds no copy of the child's
recourse model, so a manufactured cut would either exclude feasible allocations
(a wrong answer) or bound nothing (a lower bound ignoring that child's cost) --
and **both are reported as optimal rather than as degraded**, which is exactly
the distinction ruling P3 exists to preserve.

So: default **Abort**; **Retry** remains legal (re-publishing an allocation to a
child that never received it is reasonable, and `retryAppliesTo()` still
governs when it applies) and is what an allocation's failed write gets: the
identical sample is written again at the identical round, up to the policy's
retries with its backoff, and only when they are spent does the round fail
(`pf_AllocationWriteRetries`; `phase=allocation_publish; ... outcome=retry_ok |
retry_write_failed`); **Substitute** is refused. Asserted in
`tests/unit/pf_FailurePolicy_Tests.cpp` (108 -> 115 checks).

The machine table does NOT encode this. `ev_resource_response_timeout` routes to
`apply_missing_subproblem_policy` -- the SAME action the price timeout routes to
-- because one hook with one resolution path is the strongest form of "the same
policy-hook destination". The validity question is a policy question, not a
table question.

---

## 5. Warm start

**Required on the child side, and it is solver-local.** A resource child fixes
its linking variables by EQUAL BOUNDS rather than by substitution, precisely so
that the column set never changes between rounds: Clp's warm start is a basis
over a fixed column set, and a model whose columns came and went would forfeit
it. `pf_FixVariablesByAllocation()` / `pf_RestoreColumnBounds()` are that pair,
and `initialSolve()` once then `resolve()` thereafter is the sequence.

The bounds are fixed only inside each column's authored domain. An allocation
outside it is refused by name (`The allocation for '<name>' lies outside this
subproblem's authored column bounds.`), every bound changed before it is
restored, and the campaign ends `error`, never `optimal` on a model the leaf's
own bounds do not allow (`pf_e2e_resource-outside-domain`). A value past a
finite bound by no more than 1e-7 x max(1, |bound|) is that bound and is fixed
there: the master's engines hold a column inside its bounds only to their
stated primal tolerance (1e-7 for Clp and HiGHS), and HiGHS returns a basic
value formed by one subtraction one rounding past the bound it sits on
(0.3 - 0.1 = 0.19999999999999998 for a column whose floor is 0.2). The test
that follows is exact on the value fixed. The master takes its own solution to
its columns' bounds by the same rule (`pf_AllocationAtBound`) as soon as each
solve returns, so the allocation it sends, the row check of its incumbent and
the plan it publishes all read the snapped point -- what is confirmed is what
is executed. **The objective the master publishes is the executed plan's cost
at the snapped allocation, both parts of it:** the master's part -- the
engine's objective less the epigraph, moved by what the snap changed in the
master's own columns (the sum of c_j x move_j, each move signed: the snapped
value less the engine's) -- and the children's part, their costs at the
allocation they executed. A child whose declared bounds differ from the
master's still snaps against its own. A round that moved a value says so in two
records:

| Record | When | Fields |
|---|---|---|
| `PF_BENDERS_SNAP` | after the master's solve, when a value moved | `round=<r> columns=<n> largest=<the largest move> cost_change_at_most=<the sum over the moved columns of \|c_j\| x \|move_j\|> bound_part=<the master_part where it is negative, else 0: what the round's bound took from the snap>` |
| `PF_BENDERS_SNAP_COST` | after the children answer, in a round whose solve moved a value | `round=<r> own=<that sum> children=<the epigraph's weight x the sum over the moved columns of \|move_j\| x the column's slope> cost_change_at_most=<own + children> master_part=<the sum of c_j x move_j: the change applied to the master's part> slope=active_cuts bound_error_at_most=<what the round's bound can be off by> moves=<column>:<signed move>:<c_j>:<slope>[,...]` |
| `PF_BENDERS_LB_SOURCE` | every round | `round=<r> source=<dual_objective\|carried\|search_bound\|engine_objective> bound=<the round's bound, 17 digits> engine_objective=<the engine's objective> [engine_tolerance=<the optimality tolerance the integer master's engine solved with>] [note=<what was zeroed and repaired, or why no bound was formed>]` |

A column's slope is the sum of the magnitudes of its coefficients in the
children's active cuts -- their optimality cuts of the round, formed at the
snapped allocation. `cost_change_at_most` is how far the published cost can
stand from the cost at the values the engine returned: the master's part moves
by `master_part`, at most `own` in magnitude, and the children's part by at
most `children` while the children's costs are linear along the move (their
active cuts hold the slope only there).

**The plan meets every master row.** The engine's tolerance decides which
values are taken to their bounds; the contract decides what is published. The
plan -- the snapped values, the epigraph at the greater of its own value and the
children's cost -- is judged on every master row that has a side, every round,
as every point check judges a row (`pf_RowCheck.h`), at the contract's row
tolerance (`pf.contract.row_tol` x max(1, |side|)) and with no allowance from the
engine's own tolerance. A plan beyond a row's side is no incumbent; a round that
installed nothing ends the campaign `error`, `benders.no_progress`, the row
named as the model names it.

**Where the bound comes from, by the master's kind.** The bound the master
publishes is never the engine's objective at a point outside the columns'
bounds:

* **A linear master** (engine `clp`): a lower bound made on the dual side, the
  dual objective of its solve -- its row duals, a wrong-signed one set to zero
  and the rest repaired by rows where a column's bound is infinite, each
  column's term taken at the bound that makes it least, every sum rounded
  outward (`pf_ModelDualBound`, the machinery an optimality cut's right-hand side
  is made with). The best bound any round proves stands; a round whose duals give
  none carries the last forward (`source=carried`). It does not rest on the
  engine's claim of optimality, so it carries no error figure of the engine's
  (`bound_error_at_most=0`, save an accepted floor excess, below). The
  published objective is the plan's cost; where
  the plan misses a row by an amount inside the tolerance it can stand below
  the bound by that row's dual times the miss.
* **An integer master** (engine `cbc` or `highs`): its engine's global lower
  bound from its own search (`source=search_bound`), never above the engine's
  objective, and lowered by `bound_part` where the snap makes the master's own
  part cheaper. It carries `bound_error_at_most`: the optimality tolerance the
  engine solved with, as the engine states it, and, in a round whose solve moved
  a value, the children's slope figure. The integer master's engine solves with
  an optimality tolerance a thousand times tighter than the loop's (the loop's
  1e-6 gives 1e-9; Cbc's tree LPs and HiGHS's dual feasibility tolerance), and
  each round's `PF_BENDERS_LB_SOURCE` carries the value applied
  (`engine_tolerance=`). A bound from the dual side would need the engine's node
  duals, which neither engine hands out.

**The word rests on the bound.** A converged campaign is `optimal` where its gap
plus `bound_error_at_most` lies within the loop's tolerance at the epigraph's
weight (1e-6 x max(1, |c_theta|): the published gap is the epigraph's weight
times the loop's one quantity), and `feasible` otherwise, the gap, the figure
and the tolerance named in the diagnostic. On either side the figure also
carries what the floor guard accepted of the epigraph's authored floor above
the floor its children prove, rounded up and at the epigraph's weight
(`PF_BENDERS_FLOOR excess=`, benders_cut_algebra.md): the master the bound is
read from holds that floor. The children's costs are summed exactly, so costs
of opposite sign do not take a small one with them.

No SYMPHONY deferral applies here: the price path's warm-start limitation is a
SYMPHONY property, and the resource child uses Clp.

**On the master side** the LP stays warm inside Clp across added rows. An
INTEGER master rebuilds its search tree each round, and that is not laziness:
`OsiCbcSolverInterface` caches a `CbcModel` built when it first solves and rows
added afterwards do not reach that cache -- with two feasibility cuts installed
it reported a manifestly feasible master INFEASIBLE. That was measured, not
inferred. The master is therefore held in `OsiClpSolverInterface`, which handles
`addRow` correctly, and a fresh `CbcModel` is constructed over it per round when
the master is integral.

---

## 6. Pause, halt and the round boundary

The resource master honors `cmd_PAUSE` at the ROUND boundary exactly as the
price master does, through N3a's flag and with no new state (ruling D10). The
one instant at which "the in-flight round has completed and the next has not
started" is true is the top of the loop, before the master solve, and that is
where `RoundBoundaryHook` is called. `cmd_HALT` sets a stop flag consumed at the
same point, so a halt is orderly rather than mid-publish.

The listeners are thin on both sides. One rule differs from the price path and
is deliberate: **the master matches responses by EXACT round, never by
high-water mark.** A price master may use a column that arrives late -- it is
still a valid proposal. A resource master may not use a late CUT the same way:
a cut is derived from one specific allocation, and crediting it to the round in
flight would attribute a bound to an allocation that was never sent. Late
responses are dropped AND COUNTED, because a rising late count is how a slow
child distinguishes itself from a dead one.

### 6.1 Resource models remain unchanged during a cut campaign

A selective update cannot replace a resource leaf's model while the leaf has
an adopted campaign that its parent has not explicitly ended with
`cmd_ABANDON`. Between allocation requests the leaf is idle, but its parent
may still be using cuts derived from that model. Such an update is refused
with `state.unsupported_operation`; the served model and revision remain
unchanged. The leaf records the refusal on its console as
`PF_UPDATE refused service=<id> revision=<arriving> reason=resource_campaign_not_ended`
and in its readiness diagnostics as `outcome=module_refused;
reason=resource_campaign_not_ended`, with the arriving and the held revision.

An ordinary successful solve currently supplies no end signal to a resource
leaf that has already answered. Submit the revised resource problem as a new
full submission, whose release creates a new campaign and a fresh cut master,
or wait for an explicit parent abandonment before applying a selective update.
An individual leaf stop is not evidence that its parent's cut campaign ended.

---

## 7. THE GUARANTEE TABLE -- what this build actually does

**This build's row is the one marked EXECUTES.** Everything above it in the
table is machinery; that row is the claim that the machinery runs.

| Capability | Status in this build | Proven by |
|---|---|---|
| Cut algebra, both families | **BUILT** | `pf_BendersCuts_Tests`, hand-computed 2x2 to 1e-9 |
| Solver ray/dual orientation | **BUILT** | same target, through `OsiClpSolverInterface` |
| Fix-by-allocation + bound restoration | **BUILT** | same target |
| The master loop: cuts, bounds, convergence, status honesty | **BUILT** | `pf_BendersMaster_Tests`, converges to a hand-computed optimum of 40 with both cut families firing |
| Single-cut aggregation | **BUILT** | same target (the per-child form did not reach 40) |
| Wire pair `RESOURCE_ALLOCATION` / `RESOURCE_RESPONSE` | **BUILT and CARRYING SAMPLES** | `pf004b`: 6 cut messages over 3 rounds |
| Payload codecs `pf.allocation.v1` / `pf.cut.v1` | **BUILT** | `pf_ResourceEnvelope_Types_Tests` incl. cross-family rejection |
| `pf_ResponseTable` | **BUILT and EXERCISED** | `pf004b` (arming, exact-round matching, per-child waits); still NO unit target |
| Machine rows, both tables | **BUILT** | `pf_SolverStateMachine_Tests`; all ten rows now taken at runtime |
| Substitute-invalid rule | **BUILT**, validation AND runtime | `pf_FailurePolicy_Tests`; `pf_ProblemInput_Adversarial_Tests`; `pf004b-degrade` |
| Registry placement for resource roles | **BUILT** | measured before/after: exit 5 -> exit 4 |
| **A FLAT resource tree (root master -> leaf subproblems, benders) EXECUTES end to end** | **EXECUTES** | **`tests/e2e/run_resource.sh` -- objective 40.0 against an independent oracle, x3 byte-identical** |
| Abort on a missing resource child | **EXECUTES** | `run_resource.sh --degrade robot_b`: exit 9, no substitution, x3 |
| Integer recourse | **REFUSED**, validation AND runtime | `problem.integer_resource_recourse`; accept/reject units; the compiled-model check at setup |
| Nested resource (a resource boundary whose child is a mid) -- **Benders over Benders** | **CONDITIONAL.** EXECUTES when the child master is continuous-linked, binds `clp`, charges its epigraph at exactly 1 and runs to convergence; **REFUSED** otherwise, and PERMANENTLY refused for an integer child master | `d3-boben-clp-clp` SOLVE-MATCH **2.5** and `d3-boben-cbc-clp` **4.0**, both against the monolith assembled from the fixtures' own models; `d3-boben-int` refused at `--deep` on Z44 and, forced past it, at runtime on `canCertify()` -- no cut, no objective |
| A resource master below another boundary | **REFUSED** at the compatibility gate | measured, exit 4 |
| Lagrangian binding | **REFUSED** at the compatibility gate | measured, exit 4 |
| Multi-cut (one `pf_theta` per child) | **NOT BUILT** | -- |
| A mid with a resource face (upward: it ANSWERS a resource parent) | **BUILT and EXECUTES** | `pf_MidResourceFace_Tests` over a real DDS wire; `pf_BendersCertificate_Tests` for the certificate's validity and tightness; `d3-boben-clp-clp` end to end |

### 7.1 The ratchet, and exactly what it retired

N5b retires the resource runtime-compatibility notes for **one shape only**.
`resourceBoundaryIsExecutable()` in `pf_ProblemGraph_Builder.cpp` is where that
shape is spelled out, and every condition in it names something `pf004b`
actually exercised:

* paradigm `resource_directed` and binding `benders`;
* the CHILD is a leaf subproblem, **or a mid that may certify upward** -- BOB
  pass 3 widened this one clause, and `midCertifiesToResourceParent()` in the
  same file spells the conditions: the mid's downward boundaries are all
  `resource_directed`/`benders` over leaves, its resource master binds `clp`,
  `innerSolvePolicy` is `converged`, the incoming coupling names agree on both
  sides, and its epigraph carries an objective cost (the INVERSE of the rule a
  mid under a PRICE parent obeys). Integrality is not knowable at this layer and
  is refused by Z44 at `--deep` and by `canCertify()` at runtime;
* the PARENT is a master and is nobody's child, **or is itself a mid whose own
  parent couples by Benders** -- the same predicate, asked from the other end.

A document failing any condition keeps every note it had before this pass. The
three C4 controls hold: a nested-resource document that does NOT meet the
predicate above still exits 4 (`d3-ref-benders-over-benders`, whose models
describe a price problem, and `d3-ref-benders-over-dw`, whose mid couples
downward by price -- both measured at exit 4 in BOB pass 3, after the widening),
a resource master under a price parent still exits 4, and a lagrangian document
still exits 4 -- the last being the control that proves the retirement is about
the binding that was BUILT rather than about non-Dantzig-Wolfe bindings in
general.

### 7.2 Integer recourse -- REFUSED, and now enforced

Every derivation in `benders_cut_algebra.md` uses LP duality. A subproblem with
integer recourse has no such dual: the multipliers a branch-and-bound solve
reports certify nothing about the value function, so the cuts would be INVALID
rather than merely weak -- and an invalid cut is adopted by the master as a
constraint and the result reported as optimal.

N5a designed the refusal and could not enforce it, because there was no
subproblem resource mode to refuse it in. N5b lands both halves, and they are
deliberately **not** the same check:

| Where | What it sees | What it refuses |
|---|---|---|
| `pf_ProblemInput.cpp`, code `problem.integer_resource_recourse` | the DOCUMENT | an integer-capable engine (`cbc`, `symphony`, `dip`) selected for a `resourceSubproblem` role -- which is the document declaring an integer recourse |
| `pf_SubprobService_Solver_Manager::setupResourceSubproblem()` | the COMPILED MODEL | any integer column in the recourse MPS, whatever the document said |

The second is the authoritative one and the first cannot replace it: a document
may honestly select `clp` and still supply a model with `var y binary` in it,
and only the compiled model reveals that. The runtime check names the offending
column.

**Guarantee-table honesty:** the document-level rule is a proxy. It catches the
declared case and nothing else. A reader should treat "this document validated"
as evidence about the ENGINE SELECTION, and the subproblem service's
`continuous recourse confirmed` line -- which `assert_resource.sh` asserts for
both robots -- as the evidence about the MODEL.

---

## 8. What N5b actually wired, in one page

The service half, and only the service half; the algorithm is unchanged from
N5a and its arithmetic was not touched.

**RMP side** (`pf_RmpService_Solver_Manager.cpp`). `setupRmp()` branches on the
module's boundary attributes immediately after the Zimpl seam -- consuming its
artifacts, never re-entering it -- and skips `genBlockFile()` and the whole
`pf_DecompApp` construction, because a Benders master has no pricing blocks and
grows by rows. `actionBeginRmpSolve()` runs `runBendersCampaign()` instead of
`dipSolver()`. The loop's two sinks are `publishAllocation()` (arm the slot,
then write) and `collectResourceResponses()` (wait per child under the SAME
`PF_SUBPROB_REPLY_TIMEOUT_SECONDS` the price path uses, via the one shared
resolver). The round-boundary hook is `awaitResumeAtRoundBoundary()` -- the very
call the price master makes, so a paused resource master and a paused price
master are one behavior rather than two that happen to agree.

**Subproblem side** (`pf_SubprobService_Solver_Manager.cpp`). `setupSubprob()`
branches at the same point, loads the recourse MPS into `OsiClpSolverInterface`,
refuses integer columns, and builds `B` and `b` ONCE. `onAllocationEvent()`
mirrors `onReducedCostsEvent()` exactly: pause gate, then the three dispatches
that walk the machine.

**The two vocabularies.** The master publishes an allocation in ITS names, the
child fixes columns in ITS OWN, and the cut must return in the master's or it
would install a row over columns the master does not carry. The child is the
only process holding both halves of the pair, so the child translates in both
directions. `pf004b` names them differently on purpose (`y1,y2` / `z1,z2` at the
master, `g1,g2` at both robots) so the translation is exercised rather than
accidentally correct.

### 8.1 Two distribution defects this pass found and fixed

Both were pre-existing and both were invisible to the price path.

**T1-F10: the published subproblem module carried no attributes.** The comment
in `pf_OpService_OverallProblem_Listener.cpp` had said "Copy over attributes of
the associated subprob service" since the beginning and nothing ever did. The
graph's copy has them; the re-built publication copy did not. No price consumer
reads a subproblem module's attributes, so nothing noticed. The resource mode is
the first consumer, and it found the gap by not entering -- the robots ran the
SYMPHONY setup and then answered their first allocation with "A resource solve
was requested with no allocation or no prepared model."

**T1-F11: a resource child was prefaced with its master's model.** The price
path hands a child the master's declaration stub followed by the child's own
template, because a price subproblem IS a block of the master's model. A
resource child is not a block of anything. Prefacing imported the cell master's
whole variable set into each robot -- including four BINARY slot variables,
which the continuous-recourse rule then correctly refused. The paradigm now
decides which source is published, from the child's own attributes.

### 8.2 The list separator, and why it is not a comma

`pf_GraphMap` serializes the distributed graph as a CSV whose entries split on
`,` and whose two tokens split on whitespace. An attribute VALUE containing
either terminates the entry, and the loader fails mid-module rather than
mis-reading one field. The coupling lists therefore use `|`. This was measured,
not anticipated: the first `pf004b` run aborted the OverallProblem service with
`The state is st_MOD_SUB, but firstToken = y2`.

---

## 9. The distributed bound trace, verbatim

From `rmp.out` of a passing `pf004b` run. It reproduces the N5a standalone
probe's trace exactly, which is the cross-check the brief asks for -- the wired
loop and the standalone loop agree on the same instance, round for round:

```
PF_CUT round=1 child=robot_a kind=feasibility_cut installed=1 violation=2 rhs=2 coeffs=2
PF_CUT round=1 child=robot_b kind=feasibility_cut installed=1 violation=2 rhs=2 coeffs=2
PF_BENDERS_BOUND round=1 lb=0 ub=inf gap=inf installed=2
PF_CUT round=2 child=robot_a kind=optimality_cut installed=0 violation=21 rhs=27 coeffs=3 recourse=21
PF_CUT round=2 child=robot_b kind=optimality_cut installed=0 violation=21 rhs=27 coeffs=3 recourse=21
PF_CUT round=2 child=<aggregate> kind=optimality_cut installed=1 violation=42 rhs=54 coeffs=5 recourse=42 children=2
PF_BENDERS_BOUND round=2 lb=2 ub=44.000000 gap=42.000000 installed=1
PF_CUT round=3 child=robot_a kind=no_cut installed=0
PF_CUT round=3 child=robot_b kind=no_cut installed=0
PF_BENDERS_BOUND round=3 lb=40 ub=40.000000 gap=0.000000 installed=0
```

Read it against section 3's hand computation and section 2.1's aggregation rule:

* round 1 installs each robot's feasibility cut SEPARATELY, and `rhs=2` is the
  memo's hand-computed `r'b = 4 + 3 - 5 = 2`;
* round 2's per-child optimality cuts are `installed=0` -- they are NOT rows.
  The `<aggregate>` line is the row, `rhs=54 = 27 + 27` and `recourse=42 = 21 +
  21`, which is the single-cut aggregation visible in two numbers;
* round 3 adds nothing anywhere AND the gap is closed, which is the two-part
  convergence test, not either half alone.

The incumbent is `y1=1, y2=0, z1=1, z2=1` -- the same assignment the vendored
SYMPHONY reports for the monolith.

---

## 10. Still to build

1. **Multi-cut**: one `pf_theta_<child>` per child. Aggregation is CORRECT but
   converges more slowly than per-child epigraph variables would; this is
   recorded so section 2.1's rule is not mistaken for a preference. Needs a
   schema decision.
2. ~~**A mid with a resource face**~~ -- BUILT in BOB passes 1-3. What remains
   under this heading is **Benders over DW**: a resource parent over a mid whose
   downward is price-directed. Its feasibility certificate needs Phase-I pricing
   run to completion under the allocation, which an iteration-capped inner
   campaign cannot certify, and its linking system must be built over DIP's
   master rows. Deferred, with its own forward-ledger entry.
3. **A `pf_ResponseTable` unit target**, mirroring `pf_ReplyTable_Tests`,
   especially for the exact-round rejection that differs from the price path.
4. **The pause path against a live resource master.** The round-boundary hook is
   the price master's own and is called every round in `pf004b`, but no
   `cmd_PAUSE` has been published at a resource master end to end.
5. **A resource master with more than one placement per boundary.** The code
   builds one child per (boundary, placement); `pf004b` has one each.
