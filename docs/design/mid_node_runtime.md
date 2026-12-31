# Mid-node runtime (rulings D7 and D8)

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

A **mid** node is one node that is simultaneously a master to its children and
a subproblem to its parent. This memo records the D7/D8 rulings, states which
parts are **implemented and executing** as of this pass, and states which parts
are **designed but not yet built** so that nothing here reads as a description
of running code when it is not.

Status is marked per section. Read the status line before the section.

**As of N2c the mid runtime EXECUTES.** `tests/e2e/run_nested.sh` runs an
nine-process nested constellation to the independently solved oracle of 5.0,
and the mid-runtime compatibility note is retired. Sections 7.1 and 7.2 record
two defects that pass found -- one of them a wrong answer that carried
`status: optimal` and `pricing: distributed` all the way to the application.

---

## 1. The v1 one-service rule -- IMPLEMENTED

**Ruling D7, placement half.** A mid node's subproblem half and master half
MUST be placed on the same service. The builder enforces it: in the mid
coupling pass of `pf_ProblemGraph_Builder`, the two halves' placement
service-ID sets are compared as sets, and a mismatch fails the build with

```
graph.mid_placement_mismatch
```

pointing at `/topology/nodes/<nodeId>`.

**Why it is a refusal and not a warning.** The two halves share one object:
the inner model. The master half prices over it; the subproblem half reports
on it. Split across two processes there is no single inner model to be the
subject of either sentence, so a split placement is not a degraded
configuration to be warned about -- it is a topology whose semantics are
undefined. Refusing is the only answer that cannot silently price the wrong
thing.

Order is not significant. The halves are compared as sets, so an authored
ordering difference is not a mismatch.

**Bookkeeping the rule enables.** Because the halves are co-located, the
service that answers for a mid's sub-half module id IS the mid's own service.
The parent therefore records its association for a mid child through exactly
the same call it uses for a leaf, and prices both through one code path.

Marked on the sub half by the builder:

| Attribute | Value | Meaning |
|---|---|---|
| `pf.mid_sub_half` | `1` | this subproblem module is a mid's lower half, not a leaf |
| `pf.logical_master_peer_module_id.<role>` | module id | its master half |
| `pf.logical_subproblem_peer_module_id` | module id | (on the master half) its sub half |
| `pf.upward_interface_symbols` | `'\|'`-separated symbols | (on the master half) the mid's UPWARD interface: the symbol set the parent's stub declares for this mid, as the interface-closure rule below computes and validates it. Expanded over the master's compiled `.tbl` at run time by `pf_UpwardInterfaceNames()`, it is the set of columns the parent's block for this mid holds, and therefore the set the mid's upward reply is keyed on. A resource-directed mid has no other way to recover it -- it runs no `genBlockFile()`, so it has no structural interface set -- and keying the reply on anything else discards it at the parent (S-011). Absent when the set is empty: `pf_GraphMap` cannot round-trip an empty attribute value, and absent and empty mean the same to the reader. |

The compatibility gate NO LONGER refuses a mid topology. Section 4 is built, so
the note that stood here --

> The mid-node runtime is not yet implemented: distribution, placement rules,
> and serialization are in place, but the RMP service has no subproblem face.
> The definition is valid and refused at submit.

-- was RETIRED by N2c, and it was retired the only way a note may be: by a green
lane. `tests/e2e/run_nested.sh` runs a nine-process nested constellation to
the independently solved oracle of 5.0, three consecutive runs byte-identical
(section 7). A purely nested topology now carries no runtime note at all.

Nothing else moved. Resource-directed, binding, solver and returnScopes notes
all remain, and a lagrangian document still exits 4 at `pf_App --dry-run`.

---

## 2. Serialization of the dual identity -- IMPLEMENTED

**Finding T1-F4.** A mid's `.gmap` record used to carry neither half of its
dual identity: `isSubprob` was dropped and the subproblem-half source with it,
so a reconstructed mid came back as an ordinary top-level master.

`pf_GraphMap` now writes, on a `pf_Rmp_Module` record:

* an `is <0|1>` token for isSubprob; and
* when the module is a subproblem and carries subproblem source, a delimited
  subproblem-source section using the subproblem record's own `@bs`/`@es`
  listing convention.

**Ordering constraint.** The subproblem section is written between `@em` and
`@br`. `@er` is what terminates an RMP record and inserts it into the map, so
a section after `@er` would belong to nothing. Reading `@bs` in
`st_MOD_RMP_END` enters a new `st_RMP_SUB_LISTING` state; `@es` sets the
subproblem source and returns to `st_MOD_RMP_END`, leaving `@br`/`@er` (or the
next `@bm`, or end of file) to terminate the record as before.

**Version tolerance is a hard requirement and is proven.** Parsing is
token-driven, not positional, so a record written before these fields existed
has no `is` token and no `@bs` section, and loads with `isSubprob == false` and
an empty subproblem half. The unit case that proves this does not use a
hand-written string: it uses an RMP record captured verbatim from HEAD's
writer before the change.

---

## 3. Hierarchy-aware distribution -- IMPLEMENTED

**Finding T1-F5, hierarchy half.** `pf_OpService_OverallProblem_Listener` used
to treat every RMP in the graph as an independent flat master.

It now recovers the tree before publishing anything, from edges already in the
graph plus the builder's attributes -- no new wire field:

1. Every RMP's hosting service is resolved **once, up front**. A child's
   `rmpServiceId` must name the master it reports to; with more than one master
   in the graph that value could no longer be read back off whichever RMP was
   published last. (Previously it was read from the module's recipient, which
   is not set until that module's own publish loop.)
2. For each RMP, its direct children are its `findSubprobs()`. A child marked
   `pf.mid_sub_half=1` is a MID child, and its master peer's module id is in
   `pf.logical_master_peer_module_id.*`. A mid child whose master peer is
   absent from the graph aborts the whole submission with a NACK rather than
   being published as a leaf.
3. Depth is walked through the parent links, bounded by the node count so a
   cycle cannot spin.

**What is published.** Every RMP_MODULE (root and mids). SUBPROB_MODULEs for
**leaves only** -- a `pf.mid_sub_half` module is carried to the mid by the
RMP_MODULE for its master half and is never published separately, because
doing both would set up two solvers in the one mid service racing over the
same inner model. Stub/include processing is unchanged and runs over each
RMP's DIRECT children, which is adjacent-level-only by construction.

**Ordering.** Masters are published deepest-first, children before parents, so
a mid's `cmd_SETUP` is in flight before its parent's. This is publish ORDER
only. No synchronization was added; the solver machine's deferral rules own
the race.

**The mid's dual identity on the RMP_MODULE wire.** RMP_MODULE has no field
for `isSubprob` or for subproblem source, and none was added. It does carry a
general attribute sequence that the RMP service already replays onto the
reconstructed module, so the dual identity travels there:

| Attribute | Meaning |
|---|---|
| `pf.mid.is_subprob` | this master half is also somebody's subproblem |
| `pf.mid.subprob_module_id` | its sub-half module id (the `subprobId` on the pricing wire) |
| `pf.mid.parent_rmp_id` | the parent master it prices for |
| `pf.mid.parent_rmp_service_id` | that parent's service |
| `pf.mid.subprob_source` | the stub the parent generated for this block |

The subproblem-half source is the **parent's stub**, which is what declares the
interface columns the parent will send reduced costs for.

**Distribution record.** One line per module that actually goes out:

```
PF_DISTRIBUTION level=<n> nodeId=<moduleId> role=<rmp_module|mid_rmp_module|subprob_module> recipient=<serviceId>
```

`nodeId` is the module id -- the concrete identifier available at the publish
site. Before this, a run with more than one master left no evidence of which
master owned which subproblem.

---

## 4. The mid runtime in the RMP service -- IMPLEMENTED

| Part | State |
|---|---|
| 4.0 Inner-model reconciliation (the N2c ruling) | **IMPLEMENTED** -- authoring convention + build-time closure rule |
| 4.1 Wire faces (REDUCED_COSTS reader, SUBPROB_SOLUTION writer, listener) | **IMPLEMENTED** |
| 4.2 Second `pf_SolverStateMachine` on the Subprob table | **IMPLEMENTED**, zero CSV edits |
| 4.3 Objective injection (D8) -- the arithmetic | **IMPLEMENTED and unit-validated** (`pf_MidPricing`) |
| 4.3 Per-event wiring of that arithmetic into the service | **IMPLEMENTED** |
| 4.4 innerSolvePolicy stamping + the DipParams knobs | **IMPLEMENTED** |
| 4.5 Inner results envelope | **IMPLEMENTED** (gated on `pf.results.return_scope`; default: no envelope) |
| 4.6 Verb attachment for a mid master | **IMPLEMENTED** -- `cmd_SETUP` alone |

The mid-runtime compatibility note is therefore **retired**, and a nested
definition is **published rather than refused**. What earned it is
`tests/e2e/run_nested.sh` (section 7), not this table.

---

### 4.0 The reconciliation ruling, as implemented

**The question N2b left open.** A mid's inner model at runtime is the union of
the parent's generated stub for the mid's block -- which declares the interface
columns the parent will price -- and the mid's own decomposition over its
children. Two sources, one model.

**The ruling: authoring convention, not runtime splicing.** The mid's
MASTER-HALF source is self-contained with respect to its interface variables:
it declares them itself. The runtime therefore compiles exactly what N2a's
distribution hands it -- the mid's master-half source plus its children's
generated stubs -- and never splices the parent's stub of the mid into anything.
`tests/fixtures/pf003m/M_rmp.zpl` states the convention in its own header.

**Safety is enforced twice, at two different granularities.**

1. **Validation time, in `pf_ProblemGraph_Builder`'s mid coupling pass.** Every
   variable the mid's SUBPROBLEM-half model declares must also be declared by
   its MASTER-half model. Violation is
   `topology.mid_interface_unresolved` at `/topology/nodes/<nodeId>`, and it
   names EVERY missing variable at once rather than the first.

   The mid's subproblem-half model is reconstructed here the way the
   distribution builds it: the parent's master source with its `include` lines
   and its `#@begin_constraints`/`#@end_constraints` regions removed -- the stub
   generator's own convention, restated rather than re-parsed -- plus the mid's
   authored sub-half source.

   **This is the seam where both name sets are naturally in hand**, which is why
   the rule lives there rather than in `validateProblemSemantics`. The mid's two
   half-modules are both resolved by that loop, and the parent's master module
   is reachable through the incoming boundary the loop has already looked up.
   Semantic validation runs before any module exists and would have to
   re-resolve all three from the document, duplicating the placement and role
   resolution the coupling pass already performs.

   **What it can and cannot see.** At build time nothing has been compiled:
   there is no `.tbl`, so there are no full names like `PICK$1048$m1` -- those
   are Zimpl's product of a declaration and an index set read from data files at
   compile time in the services. What exists is SOURCE, so the namespace
   compared is the set of DECLARED VARIABLE BASE NAMES. That is exactly the
   granularity at which the convention is stated and exactly the granularity at
   which it is broken in practice (a renamed or forgotten declaration). A
   commented-out declaration does not satisfy it.

2. **Injection time, in `buildInjectedObjective`.** A wire name with no matching
   inner column is a structured error carrying every unmatched name. This is the
   index-level net the source-level rule cannot be: it sees real compiled
   artifacts.

**pf003m satisfies the convention, verified.** The root's stub of `M` declares
`PICK`; `M`'s sub-half template (`Sub_01.zpl`) declares nothing of its own;
`M_rmp.zpl` declares `PICK` and `CPICK`. Closure holds, and `M`'s interface
columns `PICK$1048$m1..m3` carry the same full names at both levels -- which is
what the green lane demonstrates end to end.

Unit coverage in `tests/unit/pf_VerbAttachment_Tests.cpp`
(`testMidInterfaceClosure`): an accept case, a reject case differing by ONE
renamed interface variable (asserted to carry the diagnostic code and to name
the missing variable), and a commented-out-declaration case.

### 4.1 Wire faces (D7, runtime half) -- IMPLEMENTED

When the managed module carries `pf.mid.is_subprob`, the RMP service
additionally creates:

* a **REDUCED_COSTS reader**, content-filtered on
  `subprobServiceId=<own service id>` -- the identical filter expression the
  leaf subproblem service uses on the same topic; and
* a **SUBPROB_SOLUTION writer**.

Both reuse the existing reader/writer/QoS classes.
`pf_ReducedCosts_Listener` is reused **verbatim**: the RMP service is given its
own `pf_Utilize_ReducedCosts` and its own `pf_SubprobEventQueue`, and that is
the whole of what reuse cost. The listener was already thin -- it snapshots by
value, applies the iterCount stale guard, and enqueues -- so the mid gets the
leaf's stale-guard semantics with no duplicated transport code and no edit to a
shared listener. The QoS is the leaf's, field for field, because the other end
of the exchange is the parent RMP's REDUCED_COSTS writer whose QoS was chosen
for the leaf; anything else would drop requests or fail to match.

**The faces are created LAZILY**, on the service thread, the first time a module
carrying `pf.mid.is_subprob` is managed -- not unconditionally in the service
main. Building them for every RMP service would give a root a REDUCED_COSTS
reader on a topic it also writes; content filtering keeps the samples apart, but
the writer/reader ASSOCIATION would still form, changing publication-matched
counts and liveliness callbacks on every existing lane. A mid's identity is not
known until its module arrives, so that is when they are built.

**No self-delivery.** The mid's reader is filtered on
`subprobServiceId=<own service id>` while its own REDUCED_COSTS writer addresses
its CHILDREN; its SUBPROB_SOLUTION writer addresses its PARENT while its own
SUBPROB_SOLUTION reader is filtered on `rmpServiceId=<own service id>`. Neither
face can hear itself.

Key validation (own service id and the parent-linkage ids against the module's
`pf.mid.subprob_module_id`, `pf.mid.parent_rmp_id` and
`pf.mid.parent_rmp_service_id` attributes, read off the module rather than
re-derived) runs at the head of the upward-face handler on the **service
thread**, not on the transport thread. That is a deliberate departure from the
letter of the task: the shared listener cannot carry mid-specific validation
without affecting the leaf service, and validating before any solve on the
service's own thread satisfies the intent while keeping the transport callback
thin. Nothing solves on the transport thread.

**Where the campaign actually runs.** `pumpMidPricingEvents()` is called from
the RMP service main loop's own wait -- the loop that would otherwise only be
waiting for the next module. That is the only wait a mid is ever in when a
request arrives, because a mid master half carries no `cmd_SOLVE` (section 4.6)
and `manage()` therefore returns after `cmd_SETUP` instead of entering a
campaign of its own. The drain is non-blocking, so the module path keeps its
latency.

### 4.2 Second machine (D7) -- IMPLEMENTED

A second `pf_SolverStateMachine` of kind `Subprob` alongside the existing `Rmp`
machine, instantiated only when the module is a mid. Same frozen CSV
(`tests/fixtures/pf_solver_state_transitions.csv`), **zero fixture edits** --
the Subprob table already spells every state and event a mid's upward face
needs (`ev_reduced_costs_received`, `ev_subprob_solution_ready`,
`ev_subprob_solution_published_ok`/`_failed`, `st_WAITING_REDUCED_COSTS`), and
the deferral tags work unchanged. Its `cmd_SETUP` is composed from the module's
own: a mid master half carries exactly one verb, and the upward machine mirrors
it, with the `setup_successful` guard reporting on the preparation the master
half's setup already did.

**Why two machines rather than more states in one.** The faces run concurrently
and mean different things: the master half can be mid-campaign
(`st_RUNNING_SOLVER` on the Rmp table) at the very moment the upward face is
packaging a reply (`st_SENDING_SUBPROB_SOLUTION` on the Subprob table). One
machine cannot hold both, and merging them would require inventing states the
CSV does not spell.

**The solve action does NOT bypass the master half.** The design above proposed
binding the Subprob table's solve action to a private campaign function. That is
not what shipped, and the difference is a correctness one. An inner campaign IS
an RMP solve: it raises `ev_generated_reduced_costs`,
`ev_reduced_costs_published_ok`, `ev_all_subprob_solutions_received` and finally
`ev_generated_decisions`, and the Rmp table accepts every one of those ONLY from
the states its own solve cycle passes through. Calling `dipSolver()` with the
Rmp machine parked in `st_READY` makes the very first of them illegal --
measured, as thirteen `state.command_rejected` records and a round in which no
reduced costs reached the wire at all. So the upward face drives the master half
exactly as an application's `cmd_SOLVE` would:

```
first campaign : st_READY     --cmd_SOLVE--> st_RUNNING_SOLVER  (begin_rmp_solve)
later campaigns: st_COMPLETED --cmd_SOLVE--> st_RUNNING_SOLVER  (rerun_previous_problem)
```

Both rows already exist in the frozen CSV and both bind to the same action body.
This is also the honest statement of what a mid is: a master whose solve command
arrives from its parent's prices instead of from a module.

The upward machine gets its own mutex, and its action sink is a TRACE SINK only
-- the bodies run after the lock is released, exactly as the master half's do.
Wiring the bodies into the sink as well ran every action twice, measured as two
inner campaigns per arriving request both answering the same iteration. The
existing rule is preserved: a machine lock is never held across `dipSolver()`,
across a DDS publish, or across a reply wait.

### 4.3 Objective injection (D8) -- IMPLEMENTED

`runMidInnerCampaign()`:

1. Map the arriving reduced costs onto the inner model's columns **by decision
   variable full name**, through the `fn_2_col` map the RMP manager already
   builds for its own model and already hands to `pf_DecompApp` via
   `setFn2ColMap()`. Zimpl quoting is unwrapped exactly as the leaf unwraps it.
2. Set the inner objective to those values on matched INTERFACE columns and
   **0.0 on every other column**. Zero everywhere else is the ruling, not a
   default: the interface set is whatever the parent sent, because the
   parent's stub declares it, and leaving the compiled local costs in place on
   the other columns would price the mid's own objective as well -- returning a
   column that is wrong rather than merely suboptimal.
3. Treat a wire name with no inner column as a **structured error**, collecting
   every such name so the whole disagreement is reported at once rather than
   the first name.

The injection point in DIP is `DecompApp::setModelObjective(obj, numCols)`,
with `numCols` from `m_mpsIO.getNumCols()`. DIP copies the array.

**PER-EVENT LIFECYCLE, as it shipped.** Each pricing event retires the previous
`pf_DecompApp` and builds a fresh one against the artifacts cmd_SETUP already
compiled and materialized -- **no per-event compile**, which the lane asserts as
exactly one `PF_ZIMPL timing` line per submission at the mid. Three details are
load-bearing:

* **`MILP:DataDir` is restored before every `initializeApp()`.** `DecompAuto()`
  unconditionally re-Adds `DataDir = "."` on every call (it carries DIP's own
  `main()` defaults), so by the second inner campaign the setting no longer
  points at the directory the artifacts were materialized into. A root never
  notices, because it initializes exactly once and before any `dipSolver()`.
  Measured as `Coin6001E Unable to open mps input file ./Pf.mps` and an abort on
  the second campaign.
* **The reply's key set is the mid's INTERFACE, not the names that arrived.**
  The parent publishes only the columns in its block index, so what arrives is a
  per-round subset; keying the reply on it drops the column the mid actually
  chose whenever that column was not in the request. `genBlockFile()` now
  records the columns it assigned to NO block, which at a mid are exactly its
  interface columns (a mid's inner model holds only its children's columns and
  its parent's), and that set is the reply's key set.
* **The price-call counter is read from DIP's own algorithm.** `DecompAuto()`
  captures `DecompAlgo::getPriceCallsTotal()` before it frees the algorithm,
  because the counter lives on the algorithm and there is no other moment to
  read it. It is the marker's `priceCallsTotal`; since TIDY-1 it is not the
  basis of `innerTruncated` (4.4).

**The arithmetic is `pf_MidPricing.h/.cpp`, and it is deliberately NOT in
`pf_DecompApp`.** `pf_DecompApp.h` includes `pf_RmpService_Solver_Manager.h`
and through it the generated wire types, so anything living there can only be
exercised with a constellation standing. `pf_MidPricing` depends on DIP and the
standard library and nothing else, which is what makes the unit target below
possible. The entry point is

```
computeMidColumn(artifacts, nameToColumnIndex, reducedCostsByName, interfaceNames, policy)
    -> { interfaceValuesByName, innerObjective, innerTruncated, innerExit, pricingIterations }
```

It builds the injected vector (zeros everywhere, reduced costs on matched
interface columns), calls `setModelObjective`, applies the policy's iteration
limit, runs `DecompAlgoPC` under `AlpsDecompModel`, and extracts the interface
values from the incumbent. The answer is keyed on `interfaceNames` -- the mid's
interface, as the service's is on `m_UnblockedVarFullNames` -- and never on the
names that arrived, which are only the parent's non-zero prices
(`pf_MidCoreProjectsOnInterface`). The result carries DIP's exit (`innerExit`),
and any limit's exit -- nodes, time, solutions -- marks the column truncated
(`pf_MidExitIsALimit()`; `pf_MidCoreSaysHowItEnded`). An unusable incumbent is
guarded exactly as the RMP manager guards its own (`getBestSolution()` can be
NULL with a finite bound).

**How the arithmetic was validated -- `tests/unit/pf_MidPricing_Tests.cpp`,
45 checks.** Fixture `tests/fixtures/pf003m/M_rmp.zpl`: 7 binary variables,
3 interface (`PICK$1048$m1..m3`) and 4 inner (`CPICK$...`). Its inner coupling
row forbids `(p1,q1)`, so the feasible set in interface space is exactly the
three unit vectors `m1=(p1,q2)`, `m2=(p2,q1)`, `m3=(p2,q2)`.

| Case | Reduced costs | Hand-computed argmin | Hand-computed objective | Produced |
|---|---|---|---|---|
| A | m1 1.0, m2 3.0, m3 2.0 | `m1` (1.0 < 2.0 < 3.0) | 1.0 | `m1`, 1.0 |
| B | m1 4.0, m2 -2.0, m3 5.0 | `m2` (-2.0 < 4.0 < 5.0) | -2.0 | `m2`, -2.0 |

Both to within 1e-9. The two cases FLIP the basis, so an implementation stuck
on one column cannot pass both.

**The fixture carries a deliberate trap.** `M_rmp.zpl` has a native inner cost
of 10.0 on `CPICK$10048$p1`. If the zeroing ruling were not applied, case A
would score `m1` at 1.0 + 10.0 = 11.0 and return `m3` instead. Confirmed
independently with the vendored SYMPHONY binary before the test was written:
the priced model returns `m1` at 1.0, and a not-zeroed control returns `m3` at
2.0. A test that could not tell those apart would not be testing the ruling.

Original-cost math stays parent-side and untouched. `buildVarForBlock`'s
acceptance arithmetic and the batch/serial publish discipline are not involved.

#### COLUMN PROVENANCE (BH3-D, S-001) -- IMPLEMENTED

**EVERY COLUMN OF A REMOTE BLOCK IS PROPOSED BY THE CHILD THAT OWNS IT.** Nothing
in a parent may manufacture one.

The rule exists because a master forms its view of a child block from that
child's STUB -- the rows the parent's own compile unit holds for it -- and at
depth 3 or more that view is a strict RELAXATION of what the child's subtree can
realize. Write `F[k]` for the true feasible set of child `k`'s subtree projected
onto its interface columns, and `F'[k]` for the parent's stub of it. Then
`F'[k] >= F[k]` always, with equality only when the child's whole model IS the
stub -- that is, when the child is a LEAF. Dantzig-Wolfe is exact only if every
generated point of block `k` lies in `F[k]`; column generation guarantees that
for every column the CHILD proposes and for no other.

DIP had one other source. `generateInitVars()` (`DecompAlgo.cpp:3399-3532`)
seeded each master while `nInitVars < InitVarsLimit` (default 5) by calling
`solveRelaxed()` per block; `pf_DecompApp` declines during init, because the RMP
is not yet initialized and the block is remote; and DIP's wrapper then falls back
to `subModel.solveAsMIP()` -- its built-in IP over the block's LOCAL rows, which
are `F'[k]`.

MEASURED on `d3-dwdw-symphony`, whose root's block 0 for the mid is the single
row `P0[1048,x1] + P0[1048,x2] + P0[1048,x3] == 1` with costs `(1, 3, 7)`. The
init IP bought `x1` at 1. The mid's own cap forbids `x1` -- it forces
`P1[20048,p1]` and `P1[20038,q1]` together -- so no reply ever undercut it, and
DIP reported `Optimal 4` against a hand-enumerated optimum of 6. The mid was
never asked whether `x1` was realizable, and no row of the master could have
asked: the master is lambda-only, so it holds no interface variable to bound.

The fix needs no DIP change and no modeling change. `InitVarsLimit=0`
(`DecompAuto()` in `pf_RmpService_Solver_Manager.cpp`, and
`pf_MidPricing::computeMidColumn()` so the DDS-free unit target runs the same
configuration) removes the source. DIP then begins from its artificial columns
in **Phase I**, where `redCostX = -u.A''`, and prices every block through the
batch hook from the first round. The cost is one extra pricing round per
campaign -- the textbook DW start -- and the reply-count pins in
`assert_scenario.sh`, `assert_nested.sh` and `assert_nested_reuse.sh` were
re-measured for it. **No objective moved.**

Two consequences are part of the rule rather than side effects:

* **An empty reduced-cost vector is a legitimate request** -- "every reduced cost
  on your columns is zero, return any point of your feasible set". A parent
  publishes only its NON-ZERO reduced costs, and in Phase I a block whose
  coupling rows carry no dual receives exactly zeros. A leaf has always answered
  it by zeroing its objective and applying the arrivals; a mid refused it, and
  that refusal is what made every depth >= 4 topology hang (S-003). It is gone,
  on the price face and the resource face alike.
* **Substitute is invalid for a MID child.** Substitute means "price this block
  from the parent's local copy", which is `F'[k]` -- the same relaxation, reached
  through the failure-policy path. `pf_PolicyIsValidForMidChild()` states the
  rule, and since SP-F6 (B51) the runtime enforces it: the builder stamps the
  parent's master with `pf.children.mids`, and a mid child resolves `abort` by
  default and has an explicit `substitute` refused
  (`configuration.mid_child_policy_invalid`). A mid whose inner campaign ends
  without an answer now tells its parent so -- one `solver.invalid_result`
  record from its upward face, origin its own service id, iterCount the
  parent's request -- so the parent aborts it (or reports `infeasible`, when
  the record carries `proof=confirmed`) in milliseconds instead of waiting out
  its reply deadline and pricing the stub. See `DESIGN_FAILURE_POLICY.md` P2
  and P6b.

**AN OPEN UNSOUNDNESS THIS RULE EXPOSES, RECORDED RATHER THAN FIXED.** DIP
enforces a branching decision in the SUBPROBLEM by default
(`BranchEnforceInSubProb = 1`) by bounding its LOCAL copy of the block -- which,
under column provenance, no proposer ever reads. So the moment a DW relaxation is
fractional and DIP branches, the columns priced below that node ignore the branch
and the search can exclude the true optimum while still reporting `optimal`. This
was believed not to arise ("every fixture's DW relaxation is integral"); it is
FALSE, measured, and it PRE-DATES BH3-D:

| where | evidence |
|---|---|
| pf001, pf002, pf002g | the ROOT branches, every run |
| pf003m | the root does not |
| `d3-dwdw-symphony` | the MID branches on its second inner campaign -- `nodes processed 2, nodes branched 1, best solution found at depth 1` -- and did so BEFORE BH3-D, with DIP's original init columns in place |
| `d4` / `d5` / `d6` dwdw | 6, 14 and 16 branching campaigns; d4 and d5 still reach the hand oracle, and `d6-dwdw-symphony` reports 4.0 against 5.0 |

A run that branches now announces it: `PF_FRACTIONAL_ROOT nodes=<n>` on stdout
and a structured ERROR (`solver` / `unsupported_operation`) naming
`nodes_processed`. It is DETECTION ONLY. Refusing on it would refuse pf001,
pf002 and pf002g, and the remedy -- `BranchEnforceInMaster` for remote blocks, or
carrying branch bounds to the children, or refusing a fractional root -- is a DIP
boundary decision that has not been taken.

### 4.4 innerSolvePolicy and the DipParams knobs -- IMPLEMENTED

`execution.innerSolvePolicy` is stamped by `pf_ProblemGraph_Builder`'s mid
coupling pass onto the mid's **master half** -- the half that runs the campaign
-- as `pf.inner_solve_policy`, and for `bounded_iterations` the companion
`pf.inner_iteration_bound`. Nothing is stamped on the sub half or on a leaf,
because neither runs an inner campaign.

**The bound's source.** `bounded_iterations` had no bound anywhere in the
schema: the enum was validated and then nothing consumed it. `maxIterations`
was rejected as the source because it is the OUTER cap and conflating the two
would make one field mean two things. `execution.innerIterationBound`
(integer, minimum 1) was therefore added additively, and
`bounded_iterations` without a positive bound is refused at parse
(`schema.required` at `/execution/innerIterationBound`) rather than silently
demoted to converged. The canonical document emits the field **only when set**,
so every document that predates it canonicalizes to the bytes it always did and
no existing `contentHash` moves.

**The outer cap, wired (SP-F2, S-008).** `execution.maxIterations` is stamped
on the **root** master alone, as `pf.execution.max_iterations`, and only when
positive; no mid half and no leaf carries it, so it never reaches an inner
campaign. On a price root the RMP manager hands it to DIP as
`TotalPriceItersLimit` with the ALPS `nodeLimit` at `0`, which is what makes
the stop terminal: Alps exits `AlpsExitStatusNodeLimit` and the envelope says
`iteration_limit` (`pf_App` exit 10). With `nodeLimit` `1` Alps re-processes
the capped root with fresh counters and ends `optimal` -- measured, and the
reason for `0`. DIP compares the cap only in Phase II and always runs the first
Phase II round, so a cap of N prices `max(N, phaseIRounds + 1)` rounds, and a
root that converges inside that reports `optimal` whatever the cap. On a
resource root the same attribute caps the Benders rounds. `timeLimitSeconds`
rides the same wire as `pf.execution.time_limit_seconds` (DIP `TimeLimit`; the
Benders round-boundary check) and ends `time_limit`, exit 10.

**The inner cap, wired (CAP-1, B44).** Until CAP-1 a price mid wrote its
policy's cap only to the APPLICATION's `DecompParam`
(`m_PfDecompApp_ptr->m_param.TotalPriceItersLimit`), which nothing reads: DIP
compares the ALGORITHM's own copy (`DecompAlgo.cpp:4083`), which
`DecompAlgo.h:1044` fills from `utilParam`. It was measured on a
`single_iteration` copy of `probe-d3-narrow-bottom`. Under `converged` the
mid's third campaign prices 1 Phase I and 3 Phase II rounds (4 calls). Under
`single_iteration` it priced the same 4, and DIP's own parameter dump showed
`TotalPriceItersLimit 2147483647`. `dipSolver()` now passes the mid's limit to
`DecompAuto()`, which files it the way it files the root's:
`TotalPriceItersLimit` = N with ALPS `nodeLimit` `0`. The `nodeLimit` was
measured at the mid too. With the cap alone, Alps re-processed the capped
node 0 with a fresh counter and priced one more round. With `nodeLimit` `0`,
the campaign stops at `max(N, phaseIRounds + 1)`: 2 calls on that document,
ending `Reached node limit`, which is DIP `Status = NodeLimit` on the mid's own
inner outcome. The semantics are the root's. What the parent is told: nothing
different. The capped campaign's column is a valid column, and it arrives as an
ordinary reply. The parent keeps pricing and reports its own outcome: `optimal`
5.0 in 3 rounds on that copy, the same envelope as under `converged`. The
app-side write stays as the app's record of the policy; since TIDY-1 it is not
the basis of `innerTruncated` (below).
`pf_MidPricing::computeMidColumn()` (the DDS-free unit mirror) files the cap
the same way. A resource mid applied the same policy to
`pf_BendersConfig::iterationLimit`, where it always bound -- counted from round 1,
which mid1 changed (4.4a): since mid1 both faces count the cap from the first
feasible incumbent.

**The caps are filed per campaign (TIDY-1, B57).** The RMP service builds ONE
`utilParam` per process and every campaign of that process is built from it:
a root's every submission, a mid's every inner campaign. DIP's
`UtilParameters::Add()` overwrites a key and nothing removes one, so while the
caps were filed only when given, a capped campaign left `TotalPriceItersLimit`,
ALPS `nodeLimit` `0` and `TimeLimit` behind for the next campaign of the same
process. All three are now filed by one pure function, `pf_FileDipCaps()`
(`pf_DipCaps.h`), on EVERY campaign. It files the requested value when a cap is
given, and DIP's own default when it is not. The defaults, as the vendor tree
states them: `TotalPriceItersLimit` `COIN_INT_MAX` (`DecompParam.h:610`),
`TimeLimit` `DecompBigNum` = `1.0e21` (`DecompParam.h:613`, `Decomp.h:104`),
and `nodeLimit` `ALPS_INT_MAX` (`AlpsDecompParam.h:94`; `Alps.h:150` defines
it as `COIN_INT_MAX`). An uncapped campaign therefore reads exactly what a
process that never filed the keys reads. `pf_MidPricing_Tests` files a cap of
1, then no cap, on one `utilParam`, and reads the three keys back through DIP's
own `DecompParam` and `AlpsDecompParam`. `DecompAuto()` and the unit mirror
`computeMidColumn()` both file through the function. DIP's log levels (below)
are not caps and are not among them.

**DIP's phase log (CAP-1, B53).** `PF_DIP_LOG_LEVEL` and
`PF_DIP_LOG_DEBUG_LEVEL` are integers, default `0`, read once per RMP service
process in `App_Rmp_Service.cpp`, where the service builds the `utilParam`
every app and algorithm in the process is built from. They are filed as DIP's
own `LogLevel` / `LogDebugLevel` in the DECOMP section (`DecompParam.h:38-39`,
read at `:347-348`), so one setting serves the root's solve and every mid inner
campaign. `LogLevel >= 2` prints DIP's per-round `Processing Node ... phase=`
line. `LogDebugLevel >= 3` adds `PHASEIN` / `PhaseOut` and the price-call
counters. When either is non-zero the service logs one INFO record,
`phase=setup; dip_log_level=N; dip_log_debug_level=M`. Unset or `0` files
nothing, and DIP runs exactly as before. Unlike the caps, the two levels are
process-lifetime by design and are never reset between campaigns: a
measurement run raises them for the whole run (TIDY-1 left them unchanged). The knobs are for a measurement run's
shell line only: never exported, and never set in a lane, a ladder row or a
fixture.

**`execution.convergenceTolerance` is not wired (B45, open).** The resource
setup reads `pf.execution.convergence_tolerance` into `pf_BendersConfig`, but
no module carries it. Every run uses the built-in absolute `1e-6`. CAP-1
measured why it must not simply be stamped. `pf_BendersMaster` uses the one
value both as the stopping gap and as the violation a cut must exceed to be
installed. Every d2-ben row closes its gap 42/45 -> 0 in one round, so no
loose value can stop it earlier. A value of 50 drops round 1's feasibility cuts
and spins 100 identical rounds to `iteration_limit` 0.0.
`maxIterations: 0` on a resource root keeps the built-in 100 rounds. That is an
owner ruling (SP-F2): a safety net against a Benders loop that never closes.

**The knobs, read before use.** Vendored DIP, `coin-dip-batch`:

| Knob | Header:line | Default | Semantics as read from the source |
|---|---|---|---|
| `TotalPriceItersLimit` | `DecompParam.h:63` | `COIN_INT_MAX` (`DecompParam.h:610`) | Cumulative cap on price calls for the whole algorithm. `DecompAlgo.cpp:4083` computes `isPricePossible = (RoundPriceItersLimit > 0) && (priceCallsTotal < TotalPriceItersLimit)`; `DecompAlgo.cpp:4183` turns a false `isPricePossible` into `mustSwitch = true`, which ends the pricing loop. **This is the knob that bounds a campaign.** |
| `RoundPriceItersLimit` | `DecompParam.h:65` | `COIN_INT_MAX` (`DecompParam.h:612`) | Per-round cap. `DecompAlgo.cpp:4190`: hitting it sets `considerSwitch`. Note it is also a **precondition** at `:4082` -- at `0` pricing is disabled outright, not bounded. Left at its default; the mid never writes it. |
| `TotalCutItersLimit` / `RoundCutItersLimit` | `DecompParam.h:62,64` | `COIN_INT_MAX` | Cut-side analogues. Not touched: the policy bounds pricing, not cutting. |

**The mapping applied.**

| Policy | `TotalPriceItersLimit` (since mid1: armed at the first feasible incumbent, 4.4a) |
|---|---|
| `converged` | DIP's default `COIN_INT_MAX`, filed explicitly on every campaign since TIDY-1 (B57) |
| `single_iteration` | one round after the first feasible incumbent: `priceCallsTotal` at the incumbent's round |
| `bounded_iterations` | `pf.inner_iteration_bound` = N rounds after it: `priceCallsTotal` at the incumbent's round `+ N - 1` |

**`innerTruncated` is measured, not assumed.** The memo previously proposed
`(policy != converged || DIP stopped on the limit)`, whose left disjunct
reports truncation whenever a limit is merely *set*. That is not truthful: a
campaign that converges in one pass under `single_iteration` was not truncated.
The runtime records it per path. The flag appears on the `PF_MID_INNER_END`
marker, and as `perNode[].innerTruncated` in the mid's own envelope
(`m_InnerTruncated`):

```
price path     innerTruncated = (DIP's inner exit status == AlpsExitStatusNodeLimit)
resource path  innerTruncated = (a round limit was imposed)
                                && (the outcome is IterationLimit)   [mid1: the cap is
                                counted from the incumbent, and a column is answered
                                only with one -- 4.4a]
```

Both are false for a campaign that finished inside its budget and true only
when the limit actually bit. On the price path the cap ends a campaign in one
way only: it is filed with ALPS `nodeLimit` `0`, so a bound cap leaves node 0
pregnant and Alps exits `NodeLimit`. `dipSolver()` reads that exit right after
`DecompAuto()`, before the mid's envelope is built from it. Until TIDY-1 (B58)
the price path used `(a finite limit was imposed) && (priceCallsTotal >=
limit)`. That over-reports, because a cap of N always prices
`max(N, phaseIRounds + 1)` rounds. On a `single_iteration` copy of
`probe-d3-narrow-bottom`, campaigns 1 and 2 said `innerTruncated=1` with DIP
`Status = Optimal`. The flag also never reached provenance: `m_InnerTruncated`
was set on the resource path alone, so the mid's envelope said `false` for the
campaign whose cap did bind. Measured after: the markers read 0, 0, 1 against
DIP `Optimal`, `Optimal`, `NodeLimit`, and the mid's envelope (with
`returnScopes` naming it) carries `innerTruncated: true` for that last,
capped campaign. Since HYG (B60) the unit mirror `computeMidColumn()` follows
the same rule. Its bounded case under a cap of 1 prices 3 calls and converges
(DIP `Optimal`), so it now asserts `innerTruncated = false`. No document the
unit loader can read makes a cap bind, so the `true` half is proven at the
service.

**The stream format (TIDY-1, B59).** `dipSolver()` saves std::cout's flags,
precision and fill on entry and restores them on exit with an RAII guard. DIP's
summary printing had left `fixed | showpoint` behind on a `NodeLimit` exit, so
a capped mid printed `innerObjective=4.00` where an uncapped one printed `4`.
It had also left its precision behind on a normal exit: an uncapped campaign
of d4-state-iterlimit's deeper mid printed `-3.1999998` and now prints `-3.2`.
Output printed inside `dipSolver()` keeps DIP's format.

**A mid's own bound (limits1, 19.B23; D14 b; update2 Q4).** `execution.
innerSolvePolicy` is document-global. A mid's master binding may declare its
own `solver.limits.innerIterationBound` (or inherit one from its model's
`resources.models.<id>.limits`, or carry one per instance under `perServiceId`);
the builder stamps the resolved bound on the mid's master half as
`pf.limits.innerIterationBound`, beside `pf.inner_solve_policy` and with its
source word (`pf.limits.innerIterationBoundSource`). The manager reads it where
it reads the policy, at the mid's adoption, and `pf_MidPricingPolicy::
fromAttributes()` (its four-argument form) makes THAT mid's policy
`bounded_iterations` with that bound, whatever the document's policy is; mids
without one keep the document's policy unchanged. The alternative -- refusing a
bound under a `converged` policy -- was not taken: the per-binding bound is the
more specific statement and wins, as every limit's instance, binding and model
levels do. The mid's `PF_MID` line names it at its end: `innerSolvePolicy=
bounded_iterations ... bound=<n> limit_source=<instance|binding|model>`; a mid
whose binding declares none prints the line it printed. Everything downstream
is the bounded policy's (4.4a): the cap is armed at the first feasible
incumbent, a capped column is answered only when it provably improves, else the
cap is lifted. Measured on `tests/fixtures/bh2/limits-innerbound` (midres-cap's
DW-over-Benders shape, the document `converged`, the mid's binding 1): the first
inner campaign `PF_MID_TRUNCATED_ANSWER iter=1` and `innerTruncated=1`, the
second `PF_MID_CAP_LIFTED ... not_proven_improving`, `optimal 1.0`, the monolith
agreeing; on midtrunc-d3's single-block price mid the same bound (like its own
document-global bound 1) arms the cap and lifts it, and no inner end reads
truncated.

**A mid's inner TIME cap (limits2, 19.B24; D14 f).** A Dantzig-Wolfe mid's
master binding may declare `solver.limits.innerTimeLimitSeconds` (binding,
model or instance); the builder stamps it on the mid's master half as
`pf.limits.innerTimeLimitSeconds` with its source. At every inner campaign's
start `dipSolver()` composes the cap -- `pf_ComposeInnerTimeCap()`: the declared
limit, never more than the budget the mid has left (its campaign clock's
remaining window less its level's margins, `waitBudget()`'s reading; source
`budget` when that is the smaller, at least 1 ms) -- and files it as DIP's
`TimeLimit` through `DecompAuto()`'s time parameter, the root's route. A mid
declaring none files DIP's own default, as before.

**The document's ceiling (limits2b, 19.B36; D14 f completed).** The builder
stamps the document's `execution.timeLimitSeconds` on every Dantzig-Wolfe
mid's master as on the root (the same `pf.execution.time_limit_seconds`; a
resource mid's Benders loop reads none and gets none), and it enters the mid
ONLY through the composition -- `dipSolver()`'s mid branch never takes the
raw value the root takes. The cap is the SMALLEST of the ceilings that apply:
the declared `innerTimeLimitSeconds` (`instance`, `binding`, `model`), the
document's limit LESS THE CAMPAIGN'S ELAPSED TIME (`document`; the mid's
campaign clock, dated at the campaign's arrival, W-4, less its pauses -- the
root's campaign ends at that limit measured from its start, so a raw
per-inner-campaign value would let a mid outrun its root), and the budget
(`budget`, which bounds a cap and is never one alone); the source word names
the smallest, at least 1 ms. A mid with neither a declared nor a document
limit keeps DIP's default, byte for byte.
DIP compares it on wall-clock time BETWEEN pricing rounds
(`UtilTimer::isPast()`, DecompAlgo.cpp:1835), so a campaign stops at the first
round boundary past the cap, and one that closes its gap in that round still
ends `Optimal`. A campaign DIP ended `AlpsExitStatusTimeLimit` under a filed
cap is TRUNCATED (`m_InnerTruncated`, beside the iteration cap's NodeLimit),
and it answers by 4.4a's rule with one difference: a time cap is NEVER lifted
(lifting it would spend the budget the cap exists to keep). Its incumbent is
answered as a truncated column when it provably improves
(`PF_MID_TRUNCATED_ANSWER ... cause=time_limit`), else as `best_effort`
(`PF_MID_TIME_LIMITED_ANSWER ... cause=time_limit token=best_effort`, the
token a time-limited leaf's unimproving claim carries); with no incumbent the
mid publishes no column (`mid.no_incumbent`, `inner_status=time_limit`).
`PF_MID_INNER_END` -- or `PF_MID_FAILURE_PUBLISHED` -- ends
`inner_time_limit_seconds=<n> inner_time_limit_source=<instance|binding|model|document|budget>`
(`inner_status=time_limit` when DIP stopped there). patch1 (19.B25): a patch of the
mid's `innerTimeLimitSeconds` (relayed to it by its parent, scoped to the running
campaign) takes the declared limit's place from the next inner campaign, source
`patch`, still under the document's ceiling and the budget; a patched
`innerIterationBound` makes the next inner campaign `bounded_iterations` with it
(the `PF_MID` line is printed again, `bound=<n> limit_source=patch`), and the
policy the module declared returns at the first inner campaign no patch applies
to. Because the document's
limit is stamped on every Dantzig-Wolfe mid, an update of
`execution.timeLimitSeconds` republishes the root AND every such mid (reason
`execution_changed`, exec-update1's rule: a node that reads a value is
republished when it changes; update2b's root lane amended by limits2b to
assert the root and the mid). Measured on
`tests/fixtures/bh2/limits-innertime`: a 2 s cap ends the first inner campaign
`TimeLimit` after 2.01 s, before its first incumbent, so the mid fails
`mid.no_incumbent` and the root aborts; a declared 60 s under a 20 s window is
capped by the budget at 9.991 s; the document's 2 s alone (limits2b) caps the
mid at `inner_time_limit_seconds=1.991 inner_time_limit_source=document`, the
inner campaign ends `TimeLimit` before an incumbent and the root aborts on the
mid's failure (`solver.invalid_result`, exit 9; before limits2b the mid ran
uncapped through two 5 s leaf solves and the root alone ended `time_limit`,
exit 10); the document's 60 s under a 20 s window is capped by the budget,
`9.991 ... source=budget`. THE ANSWERS UNDER A TIME CAP, seen live at
limits2b (`tests/fixtures/bh2/limits-midanswer`: midtrunc-d3's single-block
mid, whose incumbent exists after its first inner round, over a leaf slowed to
about 2.5 s a solve, the mid's `innerTimeLimitSeconds` 1): every inner campaign
stops after round 1 with an incumbent; the first answers it improving
(`PF_MID_TRUNCATED_ANSWER iter=2 priced=0 alpha_floor=1 answers=0
cause=time_limit`), the later ones unimproving (`PF_MID_TIME_LIMITED_ANSWER
iter=4 ... cause=time_limit token=best_effort`), and the root's census settles
the campaign `feasible`, unproven (`unsettled=1048@3: best_effort`), exit 10.

### 4.4a What a mid may answer (mid1, 19.B11) -- IMPLEMENTED

Four rules on one question -- what a mid hands up to its parent -- at both
faces (the price mid's inner DIP campaign, the resource mid's Benders loop
under a price parent). Ruling D10, confirmed by the owner at mid1.

**The cap starts at the first feasible incumbent (T-1).** `innerSolvePolicy`'s
cap is counted from the first round that has a feasible incumbent in hand:
`single_iteration` is ONE round after the first feasible incumbent,
`bounded_iterations` N is N rounds after it. Before the incumbent nothing caps
the campaign.

* Price face. DIP records its incumbent in `DecompAlgo::m_xhatIPBest`
  (`getXhatIPBest()`, public), and the inner app's batch pricing hook
  (`pf_DecompApp::solveRelaxedAll()`) runs once per round after the round's
  master solve. `DecompAuto()` therefore files a mid's cap WITHOUT its price
  limit (`pf_DipCaps::priceCapArmedAtIncumbent`: `TotalPriceItersLimit` at
  DIP's default, ALPS `nodeLimit` `0` as before), and the hook arms it on the
  first round that finds an incumbent, at `priceCallsTotal + N - 1`
  (`pf_ArmInnerCapAtIncumbent()`; the mid prints `PF_MID_INNER_CAP_ARMED`).
  `nodeLimit` cannot be armed later: ALPS reads it once, when the search
  starts (`AlpsKnowledgeBrokerSerial.cpp:230` passes it by value), so a capped
  campaign never branches. Where the inner master's relaxation is fractional
  the incumbent is found only by branching -- d3-dwdw-highs' mid finds it at
  node 1 under `converged` -- so the capped campaign ends `NodeLimit` with no
  incumbent. The cap's count never started: the mid prints
  `PF_MID_CAP_DEFERRED ... incumbent=none` and runs the campaign again with the
  cap lifted, to its own convergence. midsingle-d3, midbound-d3 and midcert-d3
  answer `optimal 6.0` this way (they aborted, exit 9, before mid1).
* Resource face. The cap is `pf_BendersConfig::roundsAfterIncumbentLimit`,
  which counts only rounds that END holding an incumbent (every child answered
  feasible). A feasibility cut before the incumbent counts for nothing, and the
  incumbent's own round is round 1 of the cap. `iterationLimit` still bounds
  the whole campaign. midres-cap: round 1 takes a feasibility cut, round 2
  forms the incumbent, the cap of 1 ends the campaign after it.

**No column without a feasible incumbent (T-2, D10).** An inner campaign that
ends -- by any cap, limit, stall or engine status -- with no feasible
incumbent publishes NO column. It fails its parent's request through its one
failure record (`publishMidFailureRecord()`, code `solver.invalid_result`), whose
engine message names the cause, `mid.no_incumbent`, with the inner status, the
iterations, the policy, its bound and `incumbent=none`:

```
the mid's inner campaign failed; engine=benders; termination=iteration_limit;
mid.no_incumbent: the inner campaign ended with no feasible incumbent, so the
mid publishes no column (inner_status=iteration_limit, iterations=1,
policy=bounded_iterations, bound=1, incumbent=none); rmp_id=...; iteration=1
```

The parent's mid-child rule decides: Abort by default (`error`, exit 9, the
cause in `serviceErrors`); `PF_MISSING_SUBPROB_POLICY` governs as for any mid
child. The resource projection is `pf_ProjectMidAllocation()`
(`pf_BendersMaster`): false for an empty incumbent at any status. Until mid1 it
accepted `IterationLimit`, read every interface name as 0.0 and handed that up
as a usable column (RV-009). A real feasible incumbent at y = 0 is still a
column.

**A truncated column is never exact (T-3).** A campaign is TRUNCATED when its
cap ended it after a feasible incumbent: the column is feasible, but it is not
the pricing problem's optimum.

* (a) A truncated answer carries an IMPROVING column only. The parent's
  convexity dual alpha is not on the wire, so the mid proves improvement
  against a floor alpha cannot go below: `min(1, min over the columns this mid
  answered in the parent's campaign of rc.x)`. In Phase II some column of the
  block is basic, so alpha is one of those columns' `rc.x`. In Phase I, alpha
  is that or the convexity artificial's cost, 1. A truncated column priced
  below the floor by more than twice DIP's `RedCostEpsilon` is answered
  (`PF_MID_TRUNCATED_ANSWER`). Any other column is not answered from the capped
  campaign: the mid lifts its cap and runs to convergence (`PF_MID_CAP_LIFTED
  reason=not_proven_improving`). So a mid's claim that no column improves is
  always exact, and DIP's built-in fallback for an inexact empty round is never
  entered for a mid's block.
* (b) The parent files a round that holds a truncated column as INEXACT.
  `pf_DecompApp::solveRelaxedAll()` returns `DecompSolStatFeasible`, not
  `Optimal`. DIP applies that status to every block the hook answered
  (`DecompAlgo.cpp:6406`), sets `m_isColGenExact` from it (`:6433`), and moves
  the DW bound only on an exact round (`updateObjBound`, `:1926-1929`).
* (c) The carrier: the reply's existing `retCode.value` (Messenger.idl
  `SUBPROB_SOLUTION`) = `inner_truncated`. It is empty on every mid reply
  before mid1 (a mid emits no proof token). It is never a leaf's proof token
  (`proven`, `unproven`), so the certification adjudication, which reads
  `== "proven"`, reads it as not proven, which it is. The listener already
  copies the field verbatim into the reply slot. No IDL change, no listener
  change. The serial rollback path that stored no retCode in its single
  mailbox, and so never saw the carrier (mid1 Q4), was deleted by seams2 (S-1,
  D9): every reply now goes to a slot, and the gap closed with it.
* (d) The stamps: the mid's `PF_MID_REPLY` line ends `inner_truncated=<0|1>`,
  and the parent's `phase=reply` record for a filled reply ends
  `; inner_truncated=<0|1>`. The mid's `perNode[].innerTruncated` is unchanged.
* (e) eng1b (19.B19b, B94): THE MID'S `best_effort`. Besides `inner_truncated`,
  `proven` and `unproven` (cert1), a price mid's reply carries `best_effort` when
  its inner campaign converged and its closing-claim census counted no unproven
  claim and at least one `best_effort` claim (`pf_DecompApp::
  closingClaimsBestEffort()`; `pf_MidReplyToken()`'s fourth argument): a
  `best_effort` block below it asked for an unproven answer, so the mid says the
  same word and its parent settles the campaign `feasible`, unproven, naming the
  mid. `closingClaimsProven()` is false while such a claim is counted, so a mid
  never reports an inner infeasibility as proved over one (B93's rule). A
  resource mid's reply is unchanged. Measured on midbesteffort-d3 (leaf 20048
  bound `best_effort`, forced unproven): before, the mid's inner census ended
  its campaign unsettled and the root aborted, exit 9; after, the root reads
  `token=best_effort` from 1048 and settles `feasible 6.0`, exit 10.

midtrunc-d3 shows (a) and (b). Before mid1, its third inner campaign ended
`NodeLimit` holding x3 and the root's bound went to 3.0 on that round. Now
x3's price 2 is not below the floor 1, so the cap is lifted, the campaign
converges, and the bound moves on an exact round. midres-cap's first answer
is truncated and proven improving (priced 0 against a floor of 1). It is filed
inexact: the root's round-1 bound does not move.

**A mid's own objective (T-4, XX-014).** D8 above replaces a price mid's
objective with its parent's reduced costs on every column. The monolith
oracle drops a mid's objective the same way
(`pf_MonolithAssembler.cpp`, `objectiveLive = (m == 0)`: "dropped objective"),
so an authored inner cost counts for nothing on either side. On midobj-d3 with
its cost alone, the tree and the monolith both say 6.0. Moved onto the parent's
interface columns, the same cost gives 106 on both. midobj-d3 as authored also
sets the column's USE to 100 against a capacity of 1, which makes the document
infeasible (monolith `infeasible`). The mid's inner campaign ends `Infeasible`,
and its failure now says so
(`termination=infeasible; mid.no_incumbent ... inner_status=infeasible`).
Whether an authored mid cost should be honored, refused or flagged is the
owner's (MID-1).

### 4.4b A mid stamps its own claim (cert1, 19.B12) -- IMPLEMENTED

Before cert1 a mid's reply carried no proof token (mid1 gave it one value,
`inner_truncated`), so its parent could not tell a proven closing claim from an
unproven one, and a certification policy on the mid's binding was ledgered at
the parent and "settled" on a rider reply the mid could not certify
(midpolicy-d3 at 9e612bf: `terminal_skip`, then `certified_at_terminal`, on a
reply with no token).

**The token (C-3a).** Every mid reply now carries one of three values on
`retCode.value`, decided by `pf_MidReplyToken()` (pf_MidPricing.h) at mid1's
packaging site: `inner_truncated` (unchanged: never a closing claim, never
exact); `proven` when the inner campaign CONVERGED and every closing claim it
settled on was proven -- for a price mid, DIP ended Optimal and the inner app's
closing-claim census counted no unproven claim (`closingClaimsProven()`); for a
resource mid, the Benders loop converged, which it does only on proven masters
and certified cuts; else `unproven`. The parent reads it exactly as a leaf's
token. Measured: the mid 1048's closing claims in midguar-d3, midtrunc-d3,
midsingle-d3, origin-d3 and midres-cap arrive `token=proven`, and midpolicy-d3's
root now settles the mid's claim natively (`event=proven_empty`, no rider).

**A policy on a mid's binding is refused (C-3b).** `policy.mid_binding` at the
codec (codes.md): the policy belongs on the leaves' bindings, whose proofs the
mid's claim carries up. A mid that executes a certify rider itself --
re-running its inner campaign with certification at its leaves -- is MIDCERT-1
(Phase C).

### 4.5 Inner results envelope -- IMPLEMENTED

A mid emits an envelope only if its module carries `pf.results.return_scope`.
Default: **no envelope from mids**, and the lane asserts it.

The gate is the attribute, not the route, and that distinction is now
load-bearing. A mid completes an inner campaign on EVERY pricing event, and each
completion reaches `publishOverallResults()` through the same `st_COMPLETED`
path a root's single solve does. Its master half carries RT and CID -- every
master's does, because a mid NAMED by `execution.results.returnScopes` has to be
able to return one -- so keying on the presence of a route would publish one
envelope per pricing round to the submitting application, competing with the
root's real answer and arriving first.

Provenance: a mid's reply-path degradations (a leaf under the mid substituted)
surface via N3's status relay. Out of scope here, and NOT handled by anything
in this memo.

### 4.6 Verb attachment for a mid master -- IMPLEMENTED

**Neither half of a mid carries `cmd_SOLVE`.** A mid is driven by prices on both
faces: its inner campaign exists only to answer the column its parent asked for.
A `cmd_SOLVE` on the master half would start an unasked-for campaign at
`cmd_SETUP` time -- against the mid's own native objective, which for a pricing
purpose is the wrong objective -- and, because masters are published
deepest-first, that campaign would still be in flight when the parent's first
reduced costs arrived.

The rule is stated in `attachCommands()` rather than enforced by a refusal at
the service, because a refusal would surface as `state.command_rejected` on a
perfectly well-formed topology, and the lane asserts zero of those.

`RT` and `CID` consequently ride whichever command a master actually carries.
They always belonged to the command SET rather than to any one verb in it --
`pf_Results_Gateway`'s option lookup scans every command on the module -- and
they rode the `cmd_SOLVE` only because a master always had one.

### 4.7 Readiness on both faces (SEAM-1c) -- IMPLEMENTED

A mid is a child to its parent and a master to its children, and the readiness
barrier (docs/design/readiness_barrier.md) applies on each face:

- **Upward (the child face).** When a module's `cmd_SETUP` has reached both
  machines -- `setupRmp()` adopted it (first adoption: the `!foundRmpModule`
  branch; replacement: "Retiring the previous RMP module at quiescence and
  adopting its replacement"), `manage()` reset the upward face's watermark, and
  the face took its mirrored `cmd_SETUP` -- the mid publishes ONE
  `state.module_adopted` (`publishModuleAdopted()`), origin its own service id,
  scope `subproblem:<own id>`, detail with the module id, the revision and the
  module's correlation id. Its parent does not publish round 1 of a campaign
  until that record has arrived. This is what closes B63: campaign 2's first
  prices used to reach the face before the reset, and the face's stale-price
  guard discarded them against campaign 1's watermark.
- **The upward face's campaign (ident2; SY-022 at the mid, window1 Q3;
  SY-023).** At every adoption that carries `cmd_SETUP` -- whatever state
  either machine is in -- `manage()` names the campaign the face serves and
  forgets its watermark (`m_MidUtilizeReducedCosts_ptr->adoptCampaign()`, the
  helper a leaf's `manage()` calls too). The campaign is the submission field
  of the mid's own module's `CID`, the token its parent stamps on every price
  sample; the halt block and its `PF_MID_REARM` line stay gated on the second
  machine, only the reset left the gate, so a face resting in `st_NONE` after
  an inner failure no longer discards the next campaign's first price. The
  face drops a sample of any other campaign with `pricing.foreign_submission`,
  its watermark untouched, so a parent still pricing the previous campaign
  cannot make this campaign's round 1 look stale. The mid's reply names the
  campaign it adopted (the `SUBMISSION` option of its `cmd_UTILIZE`), and its
  failure record carries its module's id, as before. Since notify2 (19.B38,
  NT-2) a reply may carry one option more, `SUBSTITUTED`, where the mid priced a
  block in place of one of its own children in the inner campaign that produced
  the answer, or was told so by a mid below for the campaign the reply names:
  entries `<path>:<cause>:<policy>:<mechanism>` joined by `,`, the path the
  service ids from the mid that answered down to the child joined by `/` (V10's
  `1048/10048:paused:substitute:dip_cbc_fallback`), at most 16 and then `+<n>`
  (pf_SubstitutionsBelow.h). The parent keeps it before the reply is routed,
  writes one `solver.pricing_diag` record (`phase=substitutions_below`), and a
  root lists the entries in its envelope; a reply with nothing to say is the bytes
  it was.
- **The downward face's campaign (ident2).** The mid's inner `pf_DecompApp`
  stamps its own module's correlation id -- the same campaign's -- on every
  sample it publishes and arms its reply slots with the same token, so one
  campaign is one token at every depth.
- **The mid's leaves finish the campaign they are in (pause1, P-3; ident2 Q1).**
  A leaf's campaign is its module's token (a leaf module carries no `CID`), and
  a leaf used to adopt an update's module between two requests: an update that
  republished the mid's leaves while campaign 2 still priced turned the mid's
  next requests into `pricing.foreign_submission` at the leaves, the root's
  `transport.timeout` on the mid, and a campaign lost to a redistribution never
  meant to change what it solves (measured: the plant held with the update
  inside the hold, campaign 2 exit 3). A leaf now HOLDS a module of a later
  revision under another token while it serves a campaign, answers every
  request of that campaign with the module it is priced against, and adopts the
  held module at its campaign boundary -- the first request under the held
  module's token (the price listener's `judge()`, `pf_PriceWatermark::hold()`),
  or the campaign's abandon; a submission's module that is not a later
  revision supersedes the held one, which is discarded with one line
  (`PF_UPDATE discarded ... superseded_by=<token>`). An arrival that is an
  EARLIER revision of the problem the held module revises does not: the held
  update is the later of the two and stays held for its boundary, and the
  arrival is refused as stale (`PF_UPDATE stale ... held_update=<revision>
  action=rejected`). A setup refused as stale changes nothing of what is
  served: the campaign the leaf's control commands answer to (an abandon, a
  limit patch) stays the served one, the abandonment marks stay, and the
  refused module is freed. A reply, and every record about a request, carries
  the REQUEST's campaign -- taken into the request's snapshot when it arrives
  -- never the campaign the leaf has adopted since. The held module's
  readiness record (`state.module_adopted` with its token) goes out when it is
  held, so a master that waits for it before its first request is not left
  waiting on the request that would release it. The mid's own deferred
  adoption (at its quiescent points) is unchanged by P-3; what it keeps when
  that point falls inside a campaign is the next bullet's. Measured: campaign 2 `optimal
  5.0` with the update inside it, no `pricing.foreign_submission`, cell_c1 and
  cell_c2 `PF_UPDATE held` and then `discarded` at campaign 3's submission,
  campaign 3 `optimal 5.0`. Since admit4 the leaf modules an update
  republishes carry the update's attribute (`pf.update.republished_children`,
  the empty list `-`), stamped by the OverallProblem service; a PRICE leaf
  does not read it, so a SUBMISSION of a later revision that reaches a leaf
  still in an earlier campaign is held the same way until its first request
  (leaf_l in that run: `PF_UPDATE campaign_boundary ...
  boundary=request iteration=2`), its readiness record published at once; a
  RESOURCE leaf reads it (readiness_barrier.md).
- **The mid keeps its campaign across an in-campaign adoption (update2,
  B102; and a root keeps the campaign its adopted module serves, update2b --
  control_plane.md s9.2, "AND AT A ROOT").** A mid adopts an update's module at its next quiescent point
  (`adoptPendingRevisionModule()`: `st_COMPLETED`, `st_NONE`,
  `st_WAITING_COSTS`, `st_WAITING_PRICES`), and with the parent paused
  between two of its requests that point is INSIDE the campaign: the module is
  retired and set up again (`PF_UPDATE adopted ... revision=2`, `PF_MID_REARM`)
  while its children still serve the campaign -- an unrepublished child on
  the module it holds, a republished one holding the update's module until
  its own boundary (the bullet above). Two things the adoption used to reset
  are the CAMPAIGN's, not the module's, and are kept. (1) The price
  iteration: the counter lives on the module (`pf_Rmp_Module::m_IterCount`),
  so the fresh module restarted at 1 and both leaves dropped the mid's next
  prices as `transport.stale_reply` (`got_iteration=1
  last_accepted_iteration=9`; 2 against 10); the inner campaign never
  completed, the root's reply wait expired (`transport.timeout` naming the
  mid, exit 9) and, the mid still wedged, campaign 3 ended
  `transport.children_not_ready` naming it. When the arriving module serves
  the campaign the retired one served -- the submission field of its `CID`,
  else its `pf.submission`, `pfCampaignOfModule()`, the rule the upward face
  and admit1's hold read -- `setupRmp()` carries the counter over
  (`PF_MID_ITER_CARRIED service=<id> module=<id> campaign=<token>
  iter=<n>`, one `state.module_adopted` record `outcome=iteration_carried`).
  (2) The campaign token the mid serves (`campaignToken()`): a mid's clock is
  keyed by that same campaign rule (the root's by its module's token, as
  before), so window1's W-2 rule keeps the clock and its window across the
  adoption, the parent's `cmd_ABANDON` of the campaign still names it, its
  relay names it to the children, and the abandon releases a readiness wait
  under the module's own token. An update's module carries the RUNNING
  campaign's `CID` and a token of its own; the readiness table keeps keying
  on the token (the leaves re-announce under it), the campaign rule decides
  only what the mid serves. Measured (pf003m, line_m paused before campaign 2
  and held 20 s, the update applied during the hold): with
  `tests/fixtures/pf003m/update_c2.json` (line_m and both of its leaves) from
  campaign 2 `error` exit 9 and campaign 3 exit 9 to both `optimal 5.0`, under
  the 60 s and the 90 s window, `PF_MID_ITER_CARRIED ... iter=10`, no stale or
  foreign record anywhere, the mid's waits after the adoption still
  `origin=arrival` (campaign 2's clock), the leaves finishing campaign 2 on
  revision 1 and adopting revision 2 at campaign 3's release (the held module
  superseded, `PF_UPDATE discarded`), re-announced and noted at the mid; with
  `update_inner_policy.json` (line_m alone) the same, the leaves retained
  (`PF_READINESS_RETAINED ... token=<campaign 2's>`), the new policy read at
  the adoption (`PF_MID ... innerSolvePolicy=bounded_iterations`) and applied
  from the parent's next request (inner iteration 3, `innerTruncated=0`).
  The bisect found no regression: the shape was red at every commit that can
  run it (f12f7bd onward for this reason; 1aee865 for pause1's earlier one);
  pause1's GREEN was the plant shape, whose mid adopts only after campaign 2.
- **Downward (the master face).** Before each inner campaign's first round the
  mid waits for its own children's records, as a root does (price:
  `solveRelaxedAll()`; resource: `runBendersCampaign()`). Its children adopt
  once per campaign and its inner campaigns share that module, so after the
  first inner campaign the wait returns at once (0 ms on d4-dwben-cbc-clp).
- **The relay.** A child's `state.module_adopted` is NOT relayed: it answers
  the mid's wait, not the parent's.
- **The knobs.** `delay_module_adoption_ms` delays the mid's adoption at the
  head of `manage()`, ahead of the upward face's reset;
  `drop_first_price_samples` makes the upward face (the same
  `pf_ReducedCosts_Listener` a leaf runs) ignore its first price samples after
  an adoption.

### 4.8 The mid's clock: the window at depth (window1, 19.B03) -- IMPLEMENTED

B74 bounded a master's waits by the application's results window, but every
master carried the SAME `pf.results.waitSeconds` and its own clock, and a mid's
clock started at its first inner solve -- so a mid's wait for its leaf always
ended AFTER its parent's wait for it (SY-001: the mid, parked in a dead
campaign's wait, could not adopt the next module; the root's readiness window
closed; a healthy campaign 2 aborted naming the mid, which then needed SIGKILL).

- **The clock starts at ADOPTION** (`setupRmp()` -> `startCampaignClock()`), at a
  root and at a mid alike. A mid re-adopting a module of the submission its
  clock already runs for (a spot update) keeps its clock; its inner campaigns
  share it. A root's rerun of a problem it already solved (a solve with no new
  adoption) restarts it, as B74's did (`noteCampaignSolveStart()`). Time spent
  in the pause loop is not counted (W-5).
- **A paused parent holds the mid's clock (pause1, D11; B90).** Before pause1 a
  root held in its pause loop stopped its own clock only: the mid, which adopted
  the campaign's module at submission and had no request yet, ran its clock
  through the hold, and the root's first request after a 55 s hold under a 60 s
  window started the mid's inner campaign already exhausted
  (`elapsed_ms=55132`, past the mid's 48 s; `window_exhausted` naming its
  healthy leaf; campaign 2 `error`, exit 9). A master that enters its pause loop
  now relays the pause to its children (docs/design/control_plane.md s3.2): the
  mid, between two of its parent's requests -- its round boundary -- stops its
  clock at the relay's arrival and relays to its own children in turn, and at
  the relayed resume it resumes its children first, then its clock
  (`clock_resumed ... site=idle`), then acknowledges; its parent resumes itself
  only after that acknowledgment (bounded, 5 s). Measured: the mid's
  `held_ms=55249` beside the root's `55269`, campaign 2 `optimal 5.0`
  (`pf_e2e_pf003m_pause_plant`). A pause addressed to the mid itself (SY-014's
  lane, `pf_e2e_pf003m_pause_line_m`) now relays to its leaves too: on its
  arrival when the mid is idle, and its own loop finds the relay made; its
  leaves are resumed first at the release.
- **A pause that reaches the mid before its campaign does holds that campaign's
  clock (update2b, B104).** The root sends `cmd_RELEASE` as it starts campaign
  2 and relays the pause about 1 ms later, from its pause loop; when both land
  in one drain of the mid's command pump, the mid applies the pause (stopping
  campaign 1's clock) and only then adopts campaign 2's held module, whose
  clock used to start running: the 55 s hold was counted, and the first inner
  wait after the resume found the window spent (`window_exhausted` at round
  0, `waited_ms=55216`; campaign 2 `error` exit 9, `solver.invalid_result`; 2
  of 20 plant-lane runs at 0796df0). A clock started while the mid is paused
  now starts stopped, and the relayed resume closes it (`clock_resumed ...
  site=idle`, `held_ms` the hold after the adoption): 20 of 20.
- **The margin grows with depth.** Modules go out deepest-first, but the
  measured adoption order on pf003m is not strictly deepest-first: the root
  and the mid adopt within the same millisecond (campaign 2 of a plain
  `--pause-when before-submit` run: the root's replacement at .677, the mid's at
  .677, its `module_adopted_published` at .678), and a busy or delayed mid
  adopts later than its parent. The same margin would at best tie the two
  deadlines, so a master keeps `pf.node_level + 1` local margins
  (`pf_MarginStepsOf()`): a root 1 x max(5 s, window/10), a mid 2 x. With
  aligned origins and hold accounting, and no shorter independent limit, a
  300 s window gives cutoffs at 270 s and 240 s. With different origins or
  holds those are offsets from different local timelines; a delayed mid can
  expire after its parent. The terminal abandonment path below then applies.
- **Every wait is bounded, readiness included** (docs/design/readiness_barrier.md
  s7), and an exhausted budget ends the inner campaign by ONE
  `transport.window_exhausted` outcome, scope `subproblem:<mid id>`
  (DESIGN_FAILURE_POLICY.md), which reaches the parent as the mid's ordinary
  failure record.
- **The parent's terminal releases the mid** (docs/design/control_plane.md s1.2).
  Where the parent's own knob is SHORTER than the budget (the operator's
  `PF_SUBPROB_REPLY_TIMEOUT_SECONDS=10` on the root's line), the mid cannot know
  it; the root's `cmd_ABANDON` at its terminal releases the mid's parked wait
  within milliseconds, the mid relays it to its outstanding children, publishes
  nothing upward, resets its upward face's watermark (the halt-to-idle path's
  second half, T1-F9's reset) and adopts the next module. A module of the dead
  campaign that reaches the mid later is retired at adoption.
- **A stopped mid answers on both faces (notify2b, 19.B42).** A `stop`
  (`cmd_HALT`) that reaches a mid serving a campaign marks that campaign
  stopped (file-scope state, by its submission token), prints `PF_CONTROL: RMP
  <id> stopped by command; answering requests with state.subproblem_stopped and
  not solving.` once, and publishes `state.rmp_stopped` and
  `state.subproblem_stopped` at iteration 0, as its pause publishes both; every
  later pricing request of that campaign is answered `state.subproblem_stopped`
  at the request's iteration, not priced. The stop is not relayed to its
  children. Its parent parks the cause `stopped` for the mid's block and
  resolves the mid's policy -- a mid child's, always abort (B51) -- so the
  campaign ends `halted`, exit 12 (measured on pf003m: the mid stopped during
  the root's hold; campaign 2 halted 0.1 s after the resume). A stop at one of
  the mid's OWN children is resolved by the mid under that child's policy:
  `substitute` prices the child's block in place, the mid's `PF_MID_SUBSTITUTED
  ... cause=stopped` and its `SUBSTITUTED` answer carry it, and the root's entry
  reads `block 0 was answered by service 1048; a block inside it (service 10048)
  was priced by substitution (stopped, policy substitute)`; `abort` ends the
  inner campaign with `termination=stopped` on the mid's failure record, which
  its parent parks as `stopped` and ends halted. Since notify2b the root's note
  for any entry a master below it priced in place of its own child uses those
  words (the c1 pause lanes' entry reads `(paused, policy substitute)`); an
  entry of the root's own child keeps its words. A mid's interrupting update
  sends `cmd_HALT` to the mid as well, and the mid cannot tell it from an
  operator's stop.

### 4.9 The mid's waits under stop and loss (waits1, 19.B06) -- IMPLEMENTED (stop, origin); NOT LANDED (loss)

Both faces of a mid are served on the service's own thread, so a mid parked in
a wait is parked on the thread its SIGTERM path needs.

- **Stop (W-1, SY-006).** The downward face's waits -- the inner campaign's
  price collect, rider and farm (`pf_DecompApp`; the serial loop was deleted
  by seams2, S-1), a
  resource-directed inner campaign's `collectResourceResponses()`, and the
  readiness barrier -- read the stop flag every 100 ms slice
  (docs/design/dds_teardown.md s1a). A stopped wait ends the INNER campaign by
  ONE `transport.service_stopping` outcome, scope `subproblem:<mid id>`,
  which reaches the parent as the mid's ordinary failure record (as
  `transport.window_exhausted` does); the stopped child is released at the
  terminal; the upward face publishes nothing more, and the service falls out
  of its main loop into the teardown. The upward face itself never waits: its
  replies and failure records are plain writes.
- **Origin (W-4, B83).** A mid's clock is dated at its campaign's arrival (its
  readiness hook's first `state.module_adopted` of the submission), like a
  root's. A mid adopts at arrival, so its `queued_ms` is 0-1 ms on every line
  measured (waits1 R3: `origin=arrival; queued_ms=1`); the origin matters at a
  root, which adopts a queued campaign only when the campaign before it ends.
  A mid's re-adoption of the submission its clock runs for keeps its clock.
- **Loss (W-3, SY-015): NOT LANDED.** A child lost under the mid is still waited
  for to the bound (the readiness knob or the budget): the liveliness record
  names no child (docs/design/rider_timeouts.md s11.6).

---

### 4.10 The terminal family at a mid (env1b, 19.B15b) -- IMPLEMENTED

**A mid's proved inner infeasibility is the verdict (B93).** When a mid's
inner campaign ends Infeasible (DIP's Phase I: no combination of the columns
its children proposed is feasible) and its census is clean -- every inner
closing claim `proven` (`closingClaimsProven()`) and no truncated column filed
in any of its rounds (`truncatedRepliesFiled()` 0, and the campaign not capped:
a truncated column is never exact, T-3) -- the mid has proved its block empty.
The rule is the mid's own reply rule, `pf_MidReplyToken()`, fed the Infeasible
terminal as the campaign's convergence: `proven` is the claim. The mid's one
failure record then carries `termination=primal_infeasible`, `proof=confirmed`
and the message `the mid's inner campaign proved its block empty: ...`, exactly
as a leaf's forwarded proof does (SP-F6, P6b), and the root's verdict
(`applyConfirmedInfeasibleVerdict()`) publishes `infeasible`, exit 2
(midobj-d3: `agree=yes`). A truncated or unproven inner infeasibility keeps the
failure, `mid.no_incumbent ... (inner_status=infeasible, ...), inner_truncated=1`
or `..., inner_claims=unproven` at the end of its message. The FIRST note of a
campaign wins, so a leaf's own forwarded proof is never replaced.

**A setup refusal at a mid is a rejection (B92).** A mid that cannot set up its
inner model publishes the first named cause at `subproblem:<mid>` (category
`validation`, correlated) and never adopts. Its parent's child-status hook
holds the record; when it names one of the campaign's children under the
campaign's correlation the parent releases its waits as W-6's abandon does
(nothing published on the DDS thread), ends the campaign before its first
result -- no request goes to the refusing child -- and publishes the same code
at its own scope with `origin=subproblem:<mid>` in the detail. At a root that
is the NACK; at a mid the same rule runs one level up. setupfail-mid: exit 9 in
3 s, both records in `serviceErrors`.

**The inner bound is 64-bit (XX-023 closes).** `innerIterationBound` is read at
the codec's width (`pf_MidPricingPolicy::fromAttributes()`, `strtoull`), and a
bound above what DIP's `TotalPriceItersLimit` can count is clamped to INT_MAX
(`totalPriceItersLimit()`, `iterationBoundClamped()`) with the stamp
`PF_CAP_CLAMPED cap=execution.innerIterationBound requested=<n>
clamped_to=2147483647 loop=inner`; 4294967297 is no longer 1 and 4294967296 no
longer 0 ("no limit"). Measured on a scratch midbound-d3 at 4294967297: the
stamp, optimal 6.0.

### 4.11 The module handoff at a mid (seams2, 19.B18; SY-010) -- IMPLEMENTED

A mid is the master most often busy when a module arrives: between its parent's
requests it is idle, but inside one -- an inner campaign on the service's main
thread, perhaps held in its pause loop -- it collects nothing. Until seams2 a
module that arrived then sat in the RMP's single slot, and the NEXT one made the
RMP_MODULE listener spin the RMP's one inbound DDS thread up to 60 s (no
`REDUCED_COSTS`, child status or command sample reached the mid meanwhile: every
matched peer went not alive at the 15 s lease) and then discarded it. Now the
listener pushes every module onto `pf_Utilize_Rmp`'s queue and returns; the
mid's main takes them oldest first, one per turn of its loop, between the same
drains as before (controls, mid requests, the child-status idle drain), so a
further module to a busy mid waits its turn. The bound is 16 waiting modules;
one past it is refused by name and freed. Measured on
`pf_e2e_pf003m_module_burst` (the mid held 60 s, two more submissions during the
hold): no module discarded on either master (was one each), no matched peer
lost during the hold (was every one, at +15 s), the root's envelopes in
submission order, every campaign ending on an envelope (campaign 4 was exit 3).
The mid takes queued modules back to back once its request ends -- a mid's
`manage()` sets up and returns -- so the burst's campaigns 2 and 3 still fail,
at the leaves and the mid alike, as `pricing.foreign_submission`: a node not yet
in a campaign adopts every newer module of the same revision on arrival
(seams2 B97; section 4.7's hold covers a later REVISION only).

**The hold at a mid and its boundary (admit1, 19.B20; B97, D12) --
IMPLEMENTED.** A mid that serves a campaign no longer adopts another
submission's module on arrival. `manage()` asks `holdQueuedMidModule()` first:
a submission's mid module (`pf.mid.is_subprob`, `cmd_SETUP`, no update's
attribute) of the SAME revision under another campaign token is kept, in
arrival order, at most 16 (one more refused by name), with one line
(`PF_ADMISSION held ... campaign=<served> held=<token> position=<n> bound=16`)
and one `state.module_adopted ... outcome=module_held` record on its own stream;
the campaign it serves keeps the module its requests are priced against. Its
BOUNDARY is its parent's release: the root starts the campaign and relays
`cmd_RELEASE` naming it (control_plane.md s8); the mid's command pump notes it
(`PF_ADMISSION release_noted`) and the mid adopts the held module at its next
idle point -- the top of `pumpMidPricingEvents()`, between two of its parent's
requests, never inside an inner solve -- through `manage()`, which sets it up,
publishes its readiness record and relays the release to the mid's own
children (`PF_ADMISSION release ... children=<ids> sent=<n>`). A module held
before the released one is dropped there by name; a release that arrives before
its module is remembered and the module adopted on arrival. Why not the first
request, as at a leaf: a mid's upward face is a `pf_Utilize_ReducedCosts` its
manager is not a friend of, so it cannot queue a campaign on the face, and a
request under a campaign the face has not adopted is dropped before the mid sees
it; the release reaches the mid on the control wire, which the mid drains
itself. The cost, measured on the burst lane: the mid adopted each later
campaign's module 1 to 2 ms after the root's release (`state.subtree_released
... phase=admission` on the root's stream against `outcome=module_held_adopted`
on the mid's), and the root's readiness barrier for each campaign waited 1 to 3
ms (`state.children_ready ... waited_ms`); every campaign `optimal 5.0` in
submission order, no `pricing.foreign_submission` anywhere
(readiness_barrier.md s4.1).

**A later revision held at a mid (admit5, 19.B43; B121) -- IMPLEMENTED.** The
hold's test took the SAME revision only; a submission's mid module of a LATER
revision (another definition of the problem, queued at the root behind the
campaign the mid serves) was not held: the mid relayed its release to its
children at once and adopted it inside the running campaign. Measured first
(M2, the pf003m twin at revision 2 -- `M_rmp_twin.zpl`, the inner coupling row's
right-hand side 0, optimum 6.0 -- queued behind campaign 2 while the root held
it): `PF_ADMISSION release service=1048 submission=<campaign 3> ... sent=2` and
`PF_UPDATE adopted service=1048 revision=2` inside campaign 2's hold, then
campaign 2's requests dropped at the mid as foreign and campaign 2 lost (exit 9,
`transport.timeout` on 1048 after 264 s), campaign 3 `transport.window_exhausted`.
Now the hold takes a later revision too -- `revision == held || revision >
held`, for a module that carries no update's mark (`pfIsUpdateModule()`); an
update's module keeps the revision gate's rule -- and the burst ends 5.0, 5.0,
6.0, the mid's `PF_ADMISSION held ... revision=2` line for campaign 3 and its
adoption at the release (`pf_e2e_pf003m_burst_later`). What it does not reach,
read: a resource leaf below a mid adopts what the mid relays, and the mid no
longer relays a held later revision early; a mid's FIRST campaign has nothing
held, and a lost release has no fallback there (readiness_barrier.md).

**Another problem's submission held at a mid (admit6, 19.B44; B125) --
IMPLEMENTED.** The hold compared revisions alone, and since admit5 the mid's
revision gate compares only within one problem id, so a submission's mid module
of ANOTHER problem id at a lower revision was not held and would be adopted
inside the campaign the mid serves (read; at the resource leaves the same
exposure was measured -- readiness_barrier.md). The test now holds it too:
`... && ((revision != 0 && (revision == held || revision > held)) ||
anotherProblem)`, `anotherProblem` true only where the arriving module's
`pf.problem_id` and the held one are both present and different (an update's
module is still never held: `!update` stands); within one id, or with an id
absent, the test is the one it was, and the release (adoptQueuedMidModule())
walks the queue by token, id-blind. Every in-id lane unchanged
(`pf_e2e_pf003m_burst_later` 3 of 3); no registered lane sends a mid two problem
ids (read).

## 4b. The pf003m fixture and its oracle -- AUTHORED, SOLVED AND RUNNING

`tests/fixtures/pf003m/` holds the nested scenario, `tests/e2e/run_nested.sh`
runs it, and the oracle was solved independently before any of it executed.

**Shape.** Root `plant` couples one leaf `L` (service 10058) and one mid `M`
(service 1048, both halves) through a single shared-capacity row. `M` is master
to `C1` (10048) and `C2` (10038).

**Why the coupling binds.** Each child's own cheapest option consumes the one
unit of shared capacity: `M` would take `m2` (cost 2, use 1) and `L` would take
`l1` (cost 1, use 1), a total use of 2 against a capacity of 1. Independent
parallel solves therefore produce an INFEASIBLE pair, and the optimum is
strictly worse than the sum of the independent minima (5.0 against 3). That is
the same property pf002 gets from its segment 8-7 contention, and it is what
makes the lane a decomposition test rather than an arithmetic test.

**The hand enumeration.** Feasible pairs, with totals:

| M | L | use | total |
|---|---|---|---|
| m1 (3, use 1) | l2 (3, use 0) | 1 | 6 |
| m2 (2, use 1) | l2 (3, use 0) | 1 | **5** |
| m3 (5, use 0) | l1 (1, use 1) | 1 | 6 |
| m3 (5, use 0) | l2 (3, use 0) | 0 | 8 |
| m1 or m2 | l1 | 2 | infeasible |

Minimum **5.0**, unique, at `M = m2` and `L = l2`, with `M` realizing `m2`
through its inner pair `(p2, q1)`.

**The oracle, solved.** `Pf_003_mono.zpl` is the hand-flattened monolith: the
root's rows and objective, plus `M`'s inner structure substituted in place of
`M`'s block. Nine variables. Solved with the vendored
`$COIN_OR_INSTALL_DIR/bin/symphony`:

```
Solution Cost: 5.0000000000
PICK$1@1  1.0     -> PICK$1048$m2
PICK$1@4  1.0     -> PICK$10058$l2
CPICK$@6  1.0     -> CPICK$10048$p2
CPICK$@7  1.0     -> CPICK$10038$q1
```

Cross-checked with `cbc`: `Optimal - objective value 5.00000000`. Both agree
with the hand enumeration, including the inner realization.

**What the oracle deliberately omits.** `M_rmp.zpl`'s native inner cost (10.0
on `CPICK$10048$p1`) is NOT in the monolith. That coefficient exists only so
the D8 zeroing ruling is observable in the unit test; in a correct run the
inner campaign zeroes it and it never reaches the objective, so including it
would make the oracle disagree with a CORRECT decomposition.

**Document.** `Pf_003.problem.json`: five nodes, four price-directed
Dantzig-Wolfe boundaries, explicit placements with both of `M`'s halves on
service 1048 (the v1 one-service rule), `execution.innerSolvePolicy`
`converged`. It parses and builds: 2 RMP modules, 4 subproblem modules,
`pf.inner_solve_policy = converged` on `M`'s master half,
`pf.mid_sub_half = 1` on its sub half, and -- since N2c -- NO runtime note.

### 4b.1 What N2c had to fix in the fixture, and why

N2b authored the fixture but never compiled its DISTRIBUTED forms: only
`M_rmp.zpl` standalone, for the unit target. Five compile units exist at
runtime (the root, the leaf L, the mid M, and the two cells), and three
authoring faults only appear once the distribution actually generates them.
All three were fixed in the FIXTURE, never by splicing at runtime.

**1. A per-service-id collection is document-wide, not per-master.** The builder
fills a `per_service_id` data collection with EVERY subproblem service id in the
document -- here `{1048, 10038, 10048, 10058}` -- and the OverallProblem listener
narrows it to the recipient only when publishing to a subproblem SERVICE. At a
master it arrives whole. So the root's `forall <s> in subprob_ids` generated rows
for M's two children, which the root has no options for, and Zimpl refused the
model outright:

```
*** Error 106: Empty LHS, constraint trivially violated
```

Fixed by guarding each level's per-child row with
`with card({<s,c> in <this level's choices>}) > 0` -- "an id that actually has
choices at this level", which is the definition of "a child of this master"
expressed in the data the master already has. It is a no-op for a flat topology.

**2. A mid's block generator needs ITS OWN children in `subprobs.data`.**
`genBlockFile()` opens a file of that literal name and matches each variable's
full name against the ids in it. The document-wide list contains the mid's own
sub-half id (1048), and the mid's interface columns `PICK$1048$*` carry that id
in their names -- so the block generator would demand a block for the mid itself
and fail the setup. Fixed by giving M's children an `all_nodes` resource
authored at `inner/subprobs.data`, which reaches the campaign under the bare
name `subprobs.data` while the document-wide collection keeps its own.

**3. A level's objective leaks columns into its children's models.** Zimpl keeps
a column that carries a non-zero objective coefficient even when no row of that
child mentions it, and the objective travels into every child as part of the
stub. So `M_rmp.zpl`'s deliberate 10.0 on `CPICK$10048$p1` kept C1's column
alive in **C2's** compiled model, and the root's cost data kept M's interface
columns alive in **L's**. Either one is a column a child could set and report,
and the parent maps replies by full name -- so it would map cleanly and be
folded into the WRONG block's proposal. Fixed by scoping each objective to the
ids of its own level (`with <s> in inner_ids` / `with <s> in subprob_ids`),
after which every compile unit is closed over exactly its own columns:

| Unit | Columns |
|---|---|
| root | `PICK$1048$m1..m3`, `PICK$10058$l1..l2` |
| L | `PICK$10058$l1..l2` |
| M | `PICK$1048$m1..m3`, `CPICK$10048$p1..p2`, `CPICK$10038$q1..q2` |
| C1 | `CPICK$10048$p1..p2` |
| C2 | `CPICK$10038$q1..q2` |

One structural change came with them: M's linking rows (`PICK[m,o] <=
CPICK[s,c]`) were renamed from `sub000_002` to `rmp_003` and moved into the
constraints block. They relate a MASTER variable to a CHILD variable, which is
the definition of a coupling constraint; naming them `sub000_*` both pushed a
master variable into a child's block and, because the row name then carries the
mid's own service id as well as a child's, assigned the row to whichever id the
block generator's substring scan hit first.

`M_rmp.mps`, `M_rmp.tbl` and `M_rmp.block` were regenerated, and the 45-check
`pf_MidPricing_Tests` gate was re-run against the corrected artifacts: still
45/45, and case A still returns `m1` at 1.0, so the D8 zeroing trap still
discriminates.

---

## 5. Cost accounting -- MEASURED

The RMP service retires its previous `pf_DecompApp` on each `cmd_SETUP`, and a
MID additionally retires one per PRICING EVENT; since COL0-F2b `releaseModules()`
retires the last one at exit. **Since COL0-F2b every retirement DELETES the
application** (C0-019, CLOSED; tf_ledger.md). Until then it ABANDONED it,
because `~DecompApp` frees `m_objective`, `m_modelR` and `m_modelC` after they
had already been freed; deleting aborted the process with a measured double
free. The cause and its fix follow.

**What frees them first (corrected by COL0-F2).** Not DIP's `DecompAlgoPC`, as
this section used to say, but our own `dipSolver()`: it builds
`std::vector<DecompApp> milpArray(numThreads + 1, *decompApp_ptr)` on every
solve -- including the non-concurrent path, which never uses it -- and the
default copies share the three pointers and free them when the vector dies at
the end of `dipSolver()`. Measured under ASan with a plain `delete` in
`retireDecompApp()` (col0f2 s3 step 6, E2, not landed): `attempting
double-free` in `DecompApp::~DecompApp` from `retireDecompApp` (the mid's
`inner_campaign` and the root's `setup` alike), first freed by
`std::vector<DecompApp>::~vector` in `dipSolver()`, allocated by
`DecompApp::setModelObjective`. Building `milpArray` only on the concurrent path
would make the app single-owner; a delete would still free the app's reply
table, which two OpenDDS threads read through a raw pointer. Both are C0-019's,
for COL0-F2b (tf_ledger.md).

**The fix (COL0-F2b).** No shipped setting reaches the concurrent path
(`MILP:Concurrent` defaults to false in `DecompParam`, the RMP service builds its
`UtilParameters` from no command line and no parameter file, and nothing in the
tree Adds the key), so `dipSolver()` lost the vector, its three sibling arrays
and the concurrent branch, and solves on `decompApp_ptr` itself;
`pf_DecompApp`'s copy constructor and copy assignment are deleted, so a copy
cannot come back (the compiler named no other copy site). The reply table is
reached through a `pf_Shared<pf_ReplyTable>` slot on the manager
(docs/design/shared_object_rule.md s3), and `retireDecompApp()` stores null
into it first, clears the campaign's state, and deletes the application on the
thread that runs the campaigns -- main, at a root's `setupRmp()`, at a mid's
next pricing event (`runMidInnerCampaign()`), and in `releaseModules()` at exit.
`~pf_DecompApp` now frees the reduced-cost request it allocates
(`m_ReducedCosts_ptr`), the one member the deletes exposed. Measured under ASan
on L7, V9 and V10: `N04` gone from every stream, root and mid, and the mid's
`N03` and `K14`/`V02` indirect blocks that hung off the abandoned applications
gone with them; C0-009's own direct blocks unchanged.

Every retirement now emits a counted record, so the cost is observable rather
than inferred:

```
PF_DECOMPAPP retire=<abandon|delete> reason=<setup|inner_campaign|exit> retired=N deleted=N abandoned=N
```

Since COL0-F2b the line always reads `retire=delete` and `abandoned=0`; `reason=exit`
is the last application, retired by `releaseModules()` after the nested lane's
cost block has been read. `releaseModules()` still runs before the participant's
teardown (a received module references no entity); the mid's two faces -- its
REDUCED_COSTS and RESOURCE_ALLOCATION filtered topics, subscriber and readers,
its SUBPROB_SOLUTION and RESOURCE_RESPONSE writers -- are freed after it, by
`releaseMidFaces()` (COL0-F2c; docs/design/dds_teardown.md).

**Measured on pf003m, three consecutive runs (before COL0-F2b).**

| Figure | Value |
|---|---|
| Retirements at the root RMP (1038) per run | 0 |
| Retirements at the mid RMP (1048) per run | 1, all `reason=inner_campaign` |
| Abandoned `pf_DecompApp` at the mid per run (flag off) | 1 |
| Mid-service `VmHWM` across the three runs | 87168 kB, 87424 kB, 87296 kB |
| Root-service `VmHWM` across the same runs | 86400 kB, 86400 kB, 86528 kB |

The root shows zero retirements because it sets up once and never re-sets-up
within a submission; the abandonment there is a per-SUBMISSION cost that a
single-submission lane does not exercise. The mid's is a per-PRICING-EVENT cost,
and pf003m converges in one root round, so one campaign and one retirement. The
mid's peak RSS sits about 800-1000 kB above the root's, on a run that abandons
exactly one application -- so the per-instance cost is under a megabyte at this
model size, and the figure that matters for a long campaign is the MULTIPLIER
(one per pricing event), not the constant.

### 5.1 The `PF_DECOMPAPP_NULL_MEMBERS` experiment -- RETIRED BY COL0-F2b

The experiment below is history: COL0-F2b removed the copies it worked around
(section 5) and the environment-gated branch with them. It is kept for the
record of what was measured.

**The hypothesis.** If the double free is caused by the base destructor freeing
exactly the three members that are freed elsewhere first (by `dipSolver()`'s
`milpArray` copies, section 5; the original text said DIP co-owns them), then
nulling those three before the
destructor runs makes a real `delete` safe. The member set is not guessed: it is
the one the abandonment comment names and the one `~DecompApp` frees
(`DecompApp.h:517-520` -- `UTIL_DELARR(m_objective)`,
`UtilDeleteMapPtr(m_modelR)`, `UTIL_DELPTR(m_modelC)`). All three are public
members of DIP's `DecompApp`, so the experiment needed no change to
`pf_DecompApp` at all -- it lives entirely in the solver manager's
`retireDecompApp()`.

**Result: CLEAN on both retirement paths.**

| Run | Path exercised | Outcome |
|---|---|---|
| `PF_DECOMPAPP_NULL_MEMBERS=1 tests/e2e/run_nested.sh` | `reason=inner_campaign` | `retired=1 deleted=1 abandoned=0`; lane PASS; assertion output byte-identical to the flag-off runs; no `double free`, `corruption`, `Aborted` or `SIGABRT` on either stream |
| `PF_DECOMPAPP_NULL_MEMBERS=1 tests/e2e/run_reuse.sh` | `reason=setup` -- the historical crash path, two submissions on one constellation | `retired=1 deleted=1 abandoned=0`; lane PASS (4.75 then 5.33); no crash markers |

`valgrind` is not installed on this machine, so no valgrind run accompanies
these.

**RECOMMENDED, NOT FLIPPED.** The flag ships default-off. Two green lanes on a
handful of deletions is evidence that the hypothesis is right, not proof that it
is right on every path a long-running service reaches -- and a wrong answer here
is a crash in production rather than a wrong number. The recommendation is that
a pass chartered for the DIP ownership boundary flip it, after exercising a
campaign with many pricing events at a mid and a re-submission loop deep enough
to retire dozens of applications.

---

## 6. Resource-directed mids

Still refused. The notes for resource-directed boundaries and non-Dantzig-Wolfe
bindings stand untouched; only the mid-runtime note was retired, and it was
retired for PRICE-DIRECTED Dantzig-Wolfe nesting, which is what the lane runs.

---

## 7. What N2c built, and what it found on the way

The N2b pass delivered the mid's ARITHMETIC and its fixture and stopped short of
the mid's PLUMBING. N2c built the plumbing. Recorded precisely, including two
findings that were not in anyone's plan.

**Built:**

1. **The wire faces (4.1)**, created lazily when a module carries
   `pf.mid.is_subprob`, with `pf_ReducedCosts_Listener` reused verbatim.
2. **The second state machine (4.2)**, on the frozen CSV with zero edits, and
   driving the master half's own solve cycle rather than bypassing it.
3. **Per-event wiring (4.3)**: a fresh `pf_DecompApp` per pricing event over the
   setup-time artifacts, the D8 injection from `pf_MidPricing`, the policy knob,
   and a measured `innerTruncated`.
4. **The interface-closure rule (4.0)**, `topology.mid_interface_unresolved`.
5. **The envelope gate (4.5)** and the mid verb rule (4.6).
6. **The lane** `tests/e2e/run_nested.sh` + `tests/e2e/assert_nested.sh`: an
   nine-process nested constellation, objective 5.0 against the independent
   oracle, participation asserted as equality per boundary at BOTH levels, five
   `PF_DISTRIBUTION` records at the right levels, exactly one `PF_ZIMPL` compile
   at the mid, and no envelope from the mid. Three consecutive runs
   byte-identical; verdict-identical under `PF_ZIMPL_BACKEND=cli`.
7. **The cost accounting and the `PF_DECOMPAPP_NULL_MEMBERS` experiment** (5).

### 7.1 Finding T1-F7: the block reduced-cost index dropped its first column

`genBlockFile()` built each block's reduced-cost index like this:

```cpp
elemVec_ptr = new vector<pfDecomp_ns::IdxAndFn>;
m_RedCostX_idx.insert(std::make_pair(blk, *elemVec_ptr));   // inserts a COPY
...
elemVec_ptr->push_back(newElem);                            // into the ORIGINAL
```

so the FIRST variable of every block was pushed into a leaked vector and never
reached the index. The consequence is silent and specific: that column's reduced
cost is never published, so the child prices it at ZERO -- the cheapest possible
price, and therefore the most likely argmin.

A flat topology survives it because the dropped column is one of many. **A mid
does not.** The root's block for M has three columns; `PICK$1048$m1` was the
dropped one, M returned it every round, and pf003m converged to **6.0** against
an oracle of **5.0** -- with `status: optimal`, `pricing: distributed`, no
degradation and no error anywhere. Exactly the class of failure the participation
checks exist to catch, one level deeper.

Fixing the insertion alone broke the inherited lanes: pf001 hung to its 300 s
timeout. The cause is a second, independent thing the leak was masking --
`pf001`/`pf002`'s master model declares `PATH_SELECTOR$<child id>`, a variable
that carries a child's service id in its NAME but appears only in `rmp_*` rows,
so the child's compiled model never contains the column. The RMP nominates block
columns by name, so with a complete index it started pricing a column the child
does not have, and the child's hard `data.mapping_failed` failed the whole round
and stranded the RMP.

**Both halves were fixed.** The insertion now yields the element that is actually
in the map, and a leaf that receives a reduced cost for a column its model does
not contain SKIPS it with a structured warning naming the column, instead of
failing the round. A child cannot price a column it does not have, and refusing
the whole round because of one is the worst of the three options: the solve
fails, nothing is published, and the RMP -- blocked waiting for that reply --
waits out its full timeout with no diagnosis on its own stream. The warning keeps
a genuine model divergence visible, and a MID keeps the stricter net:
`buildInjectedObjective()` still treats an unmatched interface name as a
structured error, because at a mid every name the parent sends is one the mid's
own master half declared and the closure rule already proved it.

With both, the six inherited lanes are verdict-identical to their baseline --
including `pf001` and `pf002`'s pinned per-subproblem reply counts -- and pf003m
reaches 5.0.

### 7.2 Finding T1-F8: the fixture's distributed forms had never been compiled

Recorded in 4b.1. The short version: authoring a nested fixture is not finished
when the master model compiles, because a hierarchy generates five compile units
and three of the faults only exist in the generated ones.

---

## 8. Explicitly deferred

Unchanged from N2b, and still not to be inferred as working:

* **Multi-column replies from a mid.** One column per pricing event.
* **Warm-started inner campaigns.** Each inner campaign builds a fresh
  `pf_DecompApp` and re-runs the existing setup/solve path.
* **Mid-level substitution relay.** Lifted by notify2 (19.B38, NT-2): a leaf
  substituted under a mid surfaces in the ROOT envelope's provenance, by the
  mid's answer (the `SUBSTITUTED` option, above); the status relay still carries
  the mid's record. Limits: a mid's own envelope (returnScopes) lists its own
  blocks; a mid below a mid is held by a unit (pf_SubstitutionsBelow_Tests) and a
  read, not a lane; an account whose reply was then not accepted stays kept; one
  answer names at most 16 blocks.
* **Multi-service mids.** Forbidden in v1 by section 1. Lifting it requires a
  distributed inner model, which is a different design, not a relaxation.
* **Deeper nesting than one mid level.** pf003m has one. Nothing in the runtime
  is written to a depth of one -- the distribution walks the tree and the faces
  are per-service -- but nothing has RUN deeper either, and that distinction is
  the whole point of this memo's status lines.
