# The resource-directed machine rows

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

This memo is written BEFORE `tests/fixtures/pf_solver_state_transitions.csv` is
touched, and it is the authority the fixture change is made against. The CSV is
the frozen record of the original state diagrams; N5 is the one pass authorized
to extend it, and only under the procedure below.

---

## 1. What is being added, and what is deliberately NOT

**Ten rows are APPENDED. No existing row changes by a single byte.**

The resource-directed loop has the same SHAPE as the price-directed one:

| | price-directed | resource-directed |
|---|---|---|
| master generates | a reduced-cost vector | an allocation |
| master publishes it, then | waits for subproblem solutions | waits for cut responses |
| each child answers with | a column proposal | a formal cut |
| a child that does not answer | hits the reply timeout -> policy hook | hits the reply timeout -> **the same policy hook** |

so the rows mirror one for one.

### 1.1 The states are REUSED, not added

The mirrored rows sit on the SAME states the price rows sit on:

| role in the resource loop | state used | its price-side meaning |
|---|---|---|
| allocation published, awaiting the publish result | `st_SENDING_REDUCED_COSTS` (legacy `st_SENDING_PRICES`) | the master is publishing what it generated, downward |
| awaiting the children's answers | `st_WAITING_SUBPROB_SOLUTION` (legacy `st_WAITING_COSTS`) | the master is waiting for its children |
| the child is solving | `st_RUNNING_SOLVER` | the child is solving |
| the child is publishing its answer | `st_SENDING_SUBPROB_SOLUTION` (legacy `st_SENDING_COSTS`) | the child is publishing its answer |
| the child is parked between rounds | `st_WAITING_REDUCED_COSTS` (legacy `st_WAITING_PRICES`) | the child is parked between rounds |

**Why reuse rather than add `st_SENDING_ALLOCATION` / `st_WAITING_RESPONSES`.**
Three reasons, in order of weight:

1. **The state enum is frozen legacy.** `pfSolver_ns::solverStates` lives in
   `pf_Globals.h` and is the 2021 enum the diagrams were drawn against. Adding
   members to it is a change to the frozen record itself, not an extension of
   the table transcribed from it.
2. **The states are named for their price-side USE but defined by their
   STRUCTURAL position** -- "the master is publishing downward", "the master is
   waiting on its children". Both descriptions are exactly true of the resource
   loop. A second pair of states would encode the same two positions twice.
3. **The queue rules come for free, and they must.** `cmd_HALT`, `cmd_ALERT`,
   `cmd_UPDATE` and the `{cmd_ADD,cmd_REMOVE,cmd_LOAD,cmd_SAVE,cmd_MESSAGE}`
   deferral group already have rows out of every one of these states. A
   resource master must halt, defer and alert exactly as a price master does --
   N3's control plane and N4's spot updates both depend on it, and both were
   built against those rows. New states would need all of them mirrored too,
   which is roughly twenty more rows carrying no new behavior, each one an
   opportunity to differ from the row it was copied from.

**The collision check, which is what the FIXTURE RULE's AMBER stop guards.** A
transition is keyed on `(machine, from_state, trigger)`. Reusing a state means
the new rows share `(machine, from_state)` with existing ones, so the rule that
must hold is: **no new row names a trigger that already has a row out of that
state on that machine.** Section 3 checks all ten, one by one. All ten triggers
are NEW EVENTS that appear nowhere in the CSV today, so no existing row's
semantics can change -- a dispatch that used to match a row still matches
exactly that row.

### 1.2 The two entry events the brief does not name

The brief names four new Rmp events (`ev_allocation_published[_failed]`,
`ev_resource_responses_received`, `ev_resource_response_timeout`) and two
Subprob families (`ev_allocation_received`, `ev_cut_published[_failed]`).

Two more are required and are added, and this is called out rather than
smuggled:

* **`ev_generated_allocation`** (Rmp), mirroring `ev_generated_reduced_costs`.
  Without it the master has no way OUT of `st_RUNNING_SOLVER` in resource mode.
  The alternative -- reusing `ev_generated_reduced_costs` -- is worse in both
  available forms: a second row with the same trigger and a different guard
  WOULD change row 10's semantics (guard evaluation order starts to matter),
  which is precisely the AMBER case; and reusing row 10 itself would run the
  action `publish_reduced_costs_to_subproblems`, which is the name the manager
  switches on to decide what to publish. It would publish prices.
* **`ev_cut_ready`** (Subprob), mirroring `ev_subprob_solution_ready`, for the
  identical reason on the child side: `package_subprob_solution_for_rmp` is the
  action that builds a COLUMN.

Both are strictly additive and neither collides.

---

## 2. The mirror map

### 2.1 Rmp table -- five rows

| # | from | new event | guard | action | to | mirrors CSV row |
|---|---|---|---|---|---|---|
| R1 | `st_RUNNING_SOLVER` | `ev_generated_allocation` | `max_iters_not_reached` | `publish_allocation_to_subproblems` | `st_SENDING_REDUCED_COSTS` | 10 |
| R2 | `st_SENDING_REDUCED_COSTS` | `ev_allocation_published` | -- | `arm_resource_response_wait_for_current_iteration` | `st_WAITING_SUBPROB_SOLUTION` | 18 |
| R3 | `st_SENDING_REDUCED_COSTS` | `ev_allocation_published_failed` | -- | `emit_failed_to_publish_allocation_and_reset` | `st_NONE` | 19 |
| R4 | `st_WAITING_SUBPROB_SOLUTION` | `ev_resource_responses_received` | -- | `resume_resource_iteration_with_responses` | `st_RUNNING_SOLVER` | 25 |
| R5 | `st_WAITING_SUBPROB_SOLUTION` | `ev_resource_response_timeout` | `policy=retry\|ignore\|fail` | `apply_missing_subproblem_policy` | `policy_dependent` | 26 |

**R5 shares row 26's ACTION NAME deliberately.** The brief requires "the SAME
policy-hook destination as the price timeout", and the strongest form of "the
same" is the same action: one hook, one resolution path,
`pf_ResolveNoSolution()` unchanged. A resource child that does not answer is
resolved by the same `pf_FailurePolicy` machinery a price child is -- with one
difference that lives in the POLICY and not in the table, namely that
`Substitute` is invalid for a resource child (see section 5).

### 2.2 Subprob table -- five rows

| # | from | new event | guard | action | to | mirrors CSV row |
|---|---|---|---|---|---|---|
| S1 | `st_READY` | `ev_allocation_received` | -- | `begin_subproblem_solve_for_allocation` | `st_RUNNING_SOLVER` | 42 |
| S2 | `st_WAITING_REDUCED_COSTS` | `ev_allocation_received` | -- | `begin_subproblem_solve_for_next_allocation` | `st_RUNNING_SOLVER` | 60 |
| S3 | `st_RUNNING_SOLVER` | `ev_cut_ready` | -- | `package_cut_for_resource_master` | `st_SENDING_SUBPROB_SOLUTION` | 48 |
| S4 | `st_SENDING_SUBPROB_SOLUTION` | `ev_cut_published` | -- | `await_next_allocation` | `st_WAITING_REDUCED_COSTS` | 53 |
| S5 | `st_SENDING_SUBPROB_SOLUTION` | `ev_cut_published_failed` | -- | `emit_failed_to_publish_cut_and_reset` | `st_NONE` | 54 |

`ev_allocation_received` needs BOTH S1 and S2 for the same reason
`ev_reduced_costs_received` has both rows 42 and 60: a child's FIRST round
arrives in `st_READY` and every later one arrives in `st_WAITING_REDUCED_COSTS`,
which is a leaf's resting state (the correction N4 section 5.1 recorded). A
resource child that had only the `st_READY` row would answer once and then
reject every subsequent allocation with `state.command_rejected`.

---

## 3. The collision check, row by row

For each new row, the triggers that ALREADY have a row out of that
`(machine, from_state)` pair in the frozen CSV:

| new row | existing triggers out of that state | new trigger | collides? |
|---|---|---|---|
| R1 `Rmp/st_RUNNING_SOLVER` | `ev_generated_reduced_costs`, `ev_generated_decisions`, `ev_max_iters_reached`, `ev_solver_failure`, `cmd_RESULTS`, `cmd_ADD/REMOVE/LOAD/SAVE/MESSAGE`, `cmd_ALERT`, `cmd_HALT` | `ev_generated_allocation` | **no** |
| R2 `Rmp/st_SENDING_PRICES` | `ev_reduced_costs_published_ok`, `ev_reduced_costs_published_failed`, `cmd_RESULTS`, `cmd_UPDATE`, `cmd_ADD/...`, `cmd_ALERT`, `cmd_HALT` | `ev_allocation_published` | **no** |
| R3 same | as above | `ev_allocation_published_failed` | **no** |
| R4 `Rmp/st_WAITING_COSTS` | `ev_all_subprob_solutions_received`, `ev_subprob_solution_timeout`, `cmd_UPDATE`, `cmd_RESULTS`, `cmd_ADD/...`, `cmd_ALERT`, `cmd_HALT` | `ev_resource_responses_received` | **no** |
| R5 same | as above | `ev_resource_response_timeout` | **no** |
| S1 `Subprob/st_READY` | `ev_reduced_costs_received`, `cmd_SOLVE`, `cmd_UPDATE`, `cmd_WAIT`, `cmd_HALT` | `ev_allocation_received` | **no** |
| S2 `Subprob/st_WAITING_PRICES` | `ev_reduced_costs_received`, `cmd_UPDATE`, `cmd_RESULTS`, `cmd_ADD/...`, `cmd_ALERT`, `cmd_HALT` | `ev_allocation_received` | **no** |
| S3 `Subprob/st_RUNNING_SOLVER` | `ev_subprob_solution_ready`, `ev_solver_failure`, `cmd_RESULTS`, `cmd_ADD/...`, `cmd_ALERT`, `cmd_HALT` | `ev_cut_ready` | **no** |
| S4 `Subprob/st_SENDING_COSTS` | `ev_subprob_solution_published_ok`, `ev_subprob_solution_published_failed`, `cmd_RESULTS`, `cmd_UPDATE`, `cmd_ADD/...`, `cmd_ALERT` | `ev_cut_published` | **no** |
| S5 same | as above | `ev_cut_published_failed` | **no** |

**No collision anywhere, so the FIXTURE RULE's AMBER stop is not reached.**
Every new trigger is an event name that does not occur in the CSV today, which
is verifiable mechanically: `git grep` for each of the nine new event names in
the pre-change fixture returns nothing.

---

## 4. The columns that carry no diagram

The CSV's `legacy_target` and `pages` columns record where each row came from
in the original state diagrams. **These ten rows come from no diagram** -- the
2021 diagrams describe price-directed decomposition only -- so:

* `legacy_target` is filled ONLY where the corrected state name differs from
  the legacy enum spelling, exactly as the mirrored rows do it, because that
  column is a name mapping and the mapping is a fact about the enum rather than
  about the diagram.
* `pages` is left EMPTY, and the `notes` column says why on every one of the
  ten rows. Writing a page number there would claim a provenance that does not
  exist; leaving it blank and saying so is the honest form. This is the first
  time the fixture carries rows without a page, and that is itself the record
  that the resource paradigm was added after the diagrams.

---

## 5. What the table does NOT decide

* **That `Substitute` is invalid for a resource child.** R5 routes a missing
  response to `apply_missing_subproblem_policy` exactly as the price timeout
  does. Whether that hook may RESOLVE to Substitute is a policy question, not a
  table question, and it is answered in `pf_FailurePolicy` and at validation:
  there is no honest local surrogate for a cut, so a definition that requests
  Substitute for a resource boundary is refused. Putting that in the table
  would have meant a resource-specific policy row, which is exactly the
  duplication section 1.1 argues against.
* **Convergence.** No row says when the loop stops. Convergence is a property
  of the bounds (`UB - LB <= tolerance` with no cut anywhere), evaluated by
  `pf_BendersMaster`, and the machine sees only the resulting
  `ev_generated_decisions` -- an EXISTING row, reused unchanged.
* **Pause.** `cmd_PAUSE`/`cmd_RESUME` are flags and never reach the machine
  (ruling D10, `docs/design/control_plane.md` section 2). The resource master
  honors them at the round boundary through the same flag, so the table needs
  nothing for them -- and the generalized lane's assertion that no
  `state.command_rejected` is ever emitted stays true for exactly the reason it
  was true before.

---

## 6. The procedure, in order

1. This memo. **(done first, by rule)**
2. Append the ten rows to the CSV. Every existing row byte-untouched; proved
   with a diff showing additions only.
3. Add the nine events to `pf_RuntimeEvent` and its name function.
4. Transcribe the ten rows into `pf_SolverStateMachine.cpp` **in CSV order**,
   at the end of each machine's block, so a diff of the table against the CSV
   still reads line by line.
5. Extend `tests/unit/pf_SolverStateMachine_Tests.cpp` so the every-row matrix
   and the negative matrix cover the new rows. The prior check total must be a
   strict subset -- nothing that was asserted stops being asserted.
