# State machine

This page describes the formal solver state machine: the two machines, the
states and triggers they are defined over, how a dispatch is resolved, and how
the resource-directed loop shares the price-directed states. The two paradigms
themselves are described under
[Decomposition paradigms](decomposition.md).

## Two machines over one state set

There are two machines, one for a master and one for a subproblem, and they
share a single state enumeration:

| State | What it means |
|---|---|
| `st_NONE` | no problem is currently being solved |
| `st_READY` | a problem is prepared and ready to solve; zero iterations have started |
| `st_RUNNING_SOLVER` | a solver is running; zero or more iterations have started |
| `st_SENDING_PRICES` | the master is publishing downward what it generated |
| `st_WAITING_COSTS` | the master is waiting for its children to answer |
| `st_SENDING_COSTS` | the child is publishing its answer upward |
| `st_WAITING_PRICES` | the child is parked between rounds |
| `st_COMPLETED` | the solve finished and results are available |

Four of those identifiers keep frozen names that say less than they should, so
the machine carries a corrected name beside each and can translate between
them:

| Frozen identifier | Corrected name |
|---|---|
| `st_SENDING_PRICES` | `st_SENDING_REDUCED_COSTS` |
| `st_WAITING_COSTS` | `st_WAITING_SUBPROB_SOLUTION` |
| `st_SENDING_COSTS` | `st_SENDING_SUBPROB_SOLUTION` |
| `st_WAITING_PRICES` | `st_WAITING_REDUCED_COSTS` |

`stateName()` returns the corrected spelling, `legacyStateName()` the frozen
one, and `stateFromName()` accepts either. The other four states carry one name
each.

The distinction the corrected names restore is a real one. What a master sends
down is a **reduced-cost vector**. What a child sends back is a **subproblem
solution**: a column proposal, not a cost vector. And a child waiting between
rounds is waiting for the next reduced-cost vector from its master; a
subproblem never waits on another subproblem.

The machine names carried in structured errors are
`pf_RmpSolverStateMachine` and `pf_SubprobSolverStateMachine`.

## The transition table

The table is a fixture: a file of comma-separated values with 76 rows (41 for
the master machine and 35 for the subproblem machine), carrying, per row, the machine, the from-state, the
trigger, an optional guard, an action name, and a to-state. The machine's
in-code table is transcribed from that fixture in fixture order, so that a diff
of one against the other reads line by line. Rows whose trigger cell names a
group of commands expand to one table entry per command.

Triggers are of two kinds. **Commands** (`cmd_SETUP`, `cmd_SOLVE`, `cmd_HALT`,
`cmd_UPDATE`, `cmd_RESULTS`, and the asynchronous group `cmd_ADD`,
`cmd_REMOVE`, `cmd_LOAD`, `cmd_SAVE`, `cmd_ALERT`, `cmd_MESSAGE`) arrive from
outside. **Runtime events** (`ev_generated_reduced_costs`,
`ev_reduced_costs_published_ok`, `ev_all_subprob_solutions_received`,
`ev_subprob_solution_timeout`, `ev_solver_failure`, and their subproblem-side
counterparts) are raised inside the [service](services.md).

### Outcomes

A dispatch returns one of five outcomes:

| Outcome | When | Effect |
|---|---|---|
| `Applied` | an ordinary row fired | run the action, then adopt the to-state |
| `NoOp` | the row's action is the explicit no-op | nothing happens, by design |
| `Deferred` | the row's action queues the command | queue a copy with a release tag; the state is unchanged |
| `PolicyDependent` | the row's to-state is decided by policy | the owner resolves the destination |
| `Rejected` | no legal transition | the state is unchanged and a structured error is emitted |

Deferred commands wait on one of three release tags
(`until_completed_or_none`, `until_waiting_costs`, and `until_waiting_prices`),
which come from the action names in the fixture rather than from a second vocabulary.

**Rejection distinguishes two cases,** and the distinction is what keeps two
different error codes meaningful. A trigger that appears nowhere in this
machine's table at all is an unsupported operation. A trigger that appears in
the table but not out of the current state is a rejected command, and the error
carries the machine, the state, and the trigger by name.

### Guards

A row with an empty guard always fires. A row with a boolean guard consults a
resolver supplied by the owning service; if the guard is false, the state does
not change and the dispatch is rejected, except for the alert rows, where the
fixture prescribes the else-branch explicitly, and a non-high-priority alert is
queued rather than rejected.

One guard is not boolean: the reply-timeout rows carry a policy guard, which is
recognized by its form, never passed to the boolean resolver, and produces a
policy-dependent outcome with the state unchanged until the owner resolves it.

## The price-directed loop

Read as a walk, the master's cycle is: from `st_NONE`, a setup or select
command prepares the problem and moves to `st_READY`. A solve command begins the
decomposition solve and moves to `st_RUNNING_SOLVER`. From there the solver
either generates a round of reduced-cost vectors, one for each block,
publishing them and moving to `st_SENDING_PRICES`, or generates terminal
decisions and moves to `st_COMPLETED`. A round whose requests went out arms the
wait and moves to `st_WAITING_COSTS`; when every block of the round has
answered, the master resumes its iteration back in `st_RUNNING_SOLVER`. A reply
that never comes raises the timeout, and the destination is chosen by the
[failure policy](../glossary.md#failure-policy).

The child's cycle mirrors it: setup to `st_READY`; an arriving reduced-cost
vector begins a solve and moves to `st_RUNNING_SOLVER`; a ready solution is
packaged and moves to `st_SENDING_COSTS`; a successful publish moves to
`st_WAITING_PRICES`, where the child rests between rounds; the next
reduced-cost vector starts the cycle again. Note where a leaf waits: a child
between rounds sits in `st_WAITING_PRICES`, not back in `st_READY`.

From every non-idle state, a halt command returns the machine to `st_NONE`, a
results command returns the most recent results, and the asynchronous command
group is either handled without a state change or queued under the deferral
rule. An update command is legal only out of the states whose rows name it: on
both machines `st_READY`, the sending state (where it is queued), and the
waiting state, and on the master `st_COMPLETED` as well. Out of `st_NONE` or
`st_RUNNING_SOLVER` it is rejected.

## The resource-directed rows

The resource-directed loop has the same shape as the price-directed one: the
master generates an allocation instead of a reduced-cost vector, publishes it,
and waits; each child answers with a formal cut instead of a column proposal; a
child that does not answer hits the same reply timeout and the same policy hook.

Ten rows of the fixture serve it, and they reuse the existing states rather
than adding new ones. The
states are named for their price-side use but *defined* by their structural
position ("the master is publishing downward", "the master is waiting on its
children"), and both descriptions hold of the resource loop. Adding
a second pair of states would encode the same two positions twice, and would
then need every halt, alert, update, and deferral row mirrored onto them:
roughly twenty more rows carrying no new behavior, each one an opportunity to
differ from the row it was copied from.

Because a transition is keyed on machine, from-state and trigger, reusing
states makes one property load-bearing: no resource row may name a trigger
that a price row out of the same state on the same machine already names. The
resource rows' nine triggers are their own (`ev_generated_allocation`,
`ev_allocation_published`, `ev_allocation_published_failed`,
`ev_resource_responses_received`, and `ev_resource_response_timeout` on the
master side; `ev_allocation_received`, `ev_cut_ready`, `ev_cut_published`, and
`ev_cut_published_failed` on the child side), so a price dispatch and a
resource dispatch never match the same row.

The reply-timeout rows on both sides share one action deliberately: one policy
hook, one resolution path. That substitution is not a legal response for a
resource child (there is no valid local surrogate for a cut) is enforced in
the failure policy and at validation, not as a second table row.

## Threading and ownership

The machine is standalone by construction. It depends on the state and command
enumerations, the runtime-event enumeration, and the standard library, and knows
nothing about the transport (the Data Distribution Service, DDS), about COIN-OR's Decomposition for Integer Programming framework (DIP) or
SYMPHONY, or about either [solver manager](../glossary.md#solver-manager).
Everything service-specific arrives through two callbacks supplied at
construction: a guard resolver and an action sink.

**The action sink is a trace sink, not the action.** It is invoked from inside
the dispatch, which the owner calls with its machine mutex held, so it must not
do work. Each manager runs the real action body from the returned action name
*after* the dispatch returns and the lock is released. This is not a stylistic
preference: the master's begin-solve action runs the decomposition solver,
which raises each round's events itself, on the same thread and through the
same mutex. Running the action under the lock deadlocks the solve.

The current state is atomic, but a dispatch is a read-modify-write across the
table plus a guard call plus an action call, so concurrent dispatches are
serialized by the owner. Both managers hold a mutex for exactly the duration of
a dispatch, and never across a publish or a solver call.

Authoritative state storage stays on the module rather than on the
[solver manager](../glossary.md#solver-manager). The
machine holds its own atomic state and is the only writer; each manager mirrors
the post-transition state into the module field immediately after a transition
is applied, so code that reads the module's state sees the machine's.

### The order of a round's events

Every block of a round is armed in a per-round [reply table](../glossary.md#reply-table) and published before
any reply is collected. The receive thread only fills a block's slot in that
table; it dispatches no event. The thread that runs the decomposition solver
raises the round's publish event after the round's last write, and the round's
one terminal event after every published block's slot has filled or timed out,
so the terminal event can never arrive ahead of the publish event it follows.
The machine's mutex is never held across a publish, so transport threads cannot
be blocked by it.

### The subproblem event loop

On the subproblem side the listeners are thin: each parses its sample,
snapshots it, enqueues it, and returns. A queue owned by the service main
thread (a mutex, a condition variable, and a deque of small tagged events for
an arriving module, an arriving reduced-cost vector, an arriving allocation,
and a stop request) is the wakeup. The solve and the reply publish run on the
service main thread, not inside a transport callback. The wait is bounded so the loop re-checks its stop flag
even when idle.

One ordering property is deliberate: an arriving reduced-cost vector is
enqueued only after the staleness check, so a stale vector never reaches the
event loop and never costs a solve.

## What two rows mean in the running system

**"All subproblem solutions" closes a round.** The row that resumes a master
iteration fires once a round, when every block published in the round has
answered and every block priced in the master's own process has priced. If any
block did not (its child never answered or reported a failure, or its request
could not be written), the round's terminal event is the reply timeout instead, and the
failure policy decides what that block's absence means.

**A failed write is one block's absence, not a failed publish.** When one
block's request cannot be written, that block is recorded as degraded with the
reason `publish_failed` ([Results](../reference/api/results.md)), and its
failure policy decides, as for a child that never answered. Only a round in
which no request went out at all raises the failed-publish event, and that row
takes the master to `st_NONE` whatever the policy says: the solve ends there.
