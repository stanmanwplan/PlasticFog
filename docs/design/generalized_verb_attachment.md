# Role-aware verb attachment on the generalized submission path

Pass 5b, branch `harden/pass-5b-generalized-path`, against `b3dc9dc`.

Written before the code change, as the gate on Phase B2. Its job is to record
what the legacy demo path actually sends -- read out of `App.cpp`, not assumed
-- and to establish that a module's role is knowable at the site that attaches
verbs. If it were not knowable there, this memo would stop AMBER instead.

**Stop-rule outcome: NOT triggered (M2).** Role is a first-class field on the
schema object the attachment site already holds.

---

## 0. The defect this closes

`pf_ProblemGraph_Builder.cpp:139-165` -- `attachCommands()` -- is a template
applied to **every** service module the builder creates (call sites `:394` and
`:422`), and it unconditionally attaches `cmd_SETUP` **and** `cmd_SOLVE`.

Subproblem modules therefore arrive at their services carrying `cmd_SOLVE`.
Each subproblem service solves immediately, with no reduced costs to solve
against, parks in `st_RUNNING_SOLVER`, and then rejects the genuine prices when
they arrive. Measured on `b3dc9dc`, domain 250 / port 12350, running the
runbook's section 3 invocation:

```
state.invalid           "A subproblem solve was requested with no reduced-cost
                        vector to solve against."   (pf_SubprobService_Solver_Manager.cpp:1590)
state.command_rejected  machine=pf_SubprobSolverStateMachine; state=st_RUNNING_SOLVER;
                        trigger=ev_reduced_costs_received   (:1378)
```

one of each per subproblem service, `0` cost replies published by any of the
three, and `pf_App` exiting **3** (timed out waiting for results).

The legacy demo path does not do this. Subproblems solve **in response to
prices**; that is the Dantzig-Wolfe contract, and it is what section 1 below
reads out of the code.

---

## 1. M1 -- the legacy demo's per-role verb sets, with citations

Everything below is from the arm of `App.cpp` that runs when
`pf_Submit_Flow::selectsGeneralizedPath()` returns false (`App.cpp:86-88`), i.e.
the hardcoded demo graph.

### 1a. The RMP module: `{ cmd_SETUP, cmd_SOLVE }`

```
App.cpp:391   command_Rmp_ptr  = new pf_Command;
App.cpp:392   command_Rmp_ptr2 = new pf_Command;
App.cpp:393   commands_Rmp_ptr = new pf_Commands;
App.cpp:395   command_Rmp_ptr->setCmd(pfCmd_ns::cmd_SETUP);
App.cpp:398   commands_Rmp_ptr->addCommand(command_Rmp_ptr);
App.cpp:399   command_Rmp_ptr2->setCmd(pfCmd_ns::cmd_SOLVE);
App.cpp:401   commands_Rmp_ptr->addCommand(command_Rmp_ptr2);
App.cpp:402   rmp_ptr->setCommands(*commands_Rmp_ptr);
```

Two verbs, in that order, on every `pf_Rmp_Module` the loop at `App.cpp:366-418`
creates. No command options are attached (`:396`, `:397` and `:400` are
commented out).

### 1b. Subproblem modules: `{ cmd_SETUP }` -- and nothing else

```
App.cpp:469   command_Subprob_ptr  = new pf_Command;
App.cpp:470   commands_Subprob_ptr = new pf_Commands;
App.cpp:472   command_Subprob_ptr->setCmd(pfCmd_ns::cmd_SETUP);
App.cpp:473   commands_Subprob_ptr->addCommand(command_Subprob_ptr);
App.cpp:474   subprob_ptr1->setCommands(*commands_Subprob_ptr);
App.cpp:475   subprob_ptr2->setCommands(*commands_Subprob_ptr);
App.cpp:476   subprob_ptr3->setCommands(*commands_Subprob_ptr);
```

One verb. This was read rather than assumed, as the brief required: `App.cpp`
declares a `command_Subprob_ptr2` at `:336`, which would be the natural place
for a second subproblem verb, and it is **never assigned and never added** --
the declaration is vestigial. `git grep -n command_Subprob_ptr2 -- App.cpp`
returns exactly one line, the declaration.

### 1c. The OverallProblem: no `pf_Commands` at all

`pf_OverallProblem` has a `setCommands()` (`pf_OverallProblem.cpp:70`) and a
`m_Commands` member (`pf_OverallProblem.h:128`), and the demo calls neither.
The object it publishes carries a recipient (`App.cpp:352`), an id (`:356`) and
the graph (`:707`); its command set stays empty through `publish()` at `:730`.

So "which verbs go to the overall module" has the answer **none**, and the
generalized builder agrees with it by construction: it creates no module for
the overall problem at all -- `candidate.overallProblemId` is an id
(`pf_ProblemGraph_Builder.cpp:550`), not a module, and `attachCommands()` is
never reachable for it.

### 1d. Data-collection and physical-node modules: none

The demo creates five `pf_DataCollection_Module`s (`App.cpp:508-512`) and one
`pf_PhysicalNode_Module` per service, and attaches commands to none of them.
The generalized builder matches this already: `attachCommands()` is called at
`:394` and `:422` only, which are the master and subproblem arms; the data
module built at `:435-483` and the physical nodes built at `:339-358` are never
passed to it.

### 1e. Verb sets that are NOT part of this table

`App.cpp:233-273` builds a `cmd_REQUEST` with `R`/`S`/`N` options and publishes
it to the **Register service**. That is a service-to-service request, not a
module verb, and `pf_Submit_Flow.cpp:545-551` already mints its own equivalent
on the generalized path. Out of scope here.

---

## 2. M2 -- is role knowable at `attachCommands()`?

**Yes, cleanly, and not by naming convention.**

`attachCommands()` is called from inside the loop at
`pf_ProblemGraph_Builder.cpp:360-521`, which iterates
`problem.nodes -> node.services` and holds, at both call sites:

| In scope at the call site | Type | What it says |
|---|---|---|
| `service.role` | `pf_ServiceRole` | `PriceMaster` / `ResourceMaster` / `PriceSubproblem` / `ResourceSubproblem` |
| `node.role` | `pf_ProblemNodeRole` | `Master` / `Mid` / `Subproblem` |
| `node.level` | `int` | 0 for the root |
| `isMasterRole(service.role)` | `bool` | the branch predicate already selecting the two arms (`:49-52`) |

The two call sites are already **inside** the `isMasterRole()` branch: `:394` is
in the master arm and `:422` is in the subproblem arm. The dispatch this memo
needs therefore exists at the site already; the change is to stop discarding it.

Nothing in the decision depends on a module id, a service id, a directory name
or a string prefix. `pf_ServiceRole` is a schema enum parsed by the input layer
(`pf_ProblemInput::toString`, used for the attribute `pf.service_role` at
`:103`/`:118`), so a definition that omits or misspells a role fails validation long
before the builder runs.

### The mid-node pair

A `Mid` node holds both a subproblem binding (its parent's child) and a master
binding (its own children's master), and the builder creates **two distinct
modules** for it -- one in each arm -- then couples them at `:523-548`
(`setIsSubprob(true)` on the master, peer-id attributes both ways). Each of the
two modules passes through `attachCommands()` under its **own**
`service.role`, so the pair resolves member-by-member with no extra machinery:
the master half gets the master set, the subproblem half gets the subproblem
set. The table in section 3 is stated per service role for exactly this reason.

---

## 3. M3 -- the attachment table

| Module built for | `service.role` | Verbs attached | Options |
|---|---|---|---|
| price master (root or mid) | `PriceMaster` | `cmd_SETUP`, `cmd_SOLVE` | `RT`, `CID` on the `cmd_SOLVE` |
| resource master (projected onto `pf_Rmp_Module`) | `ResourceMaster` | `cmd_SETUP`, `cmd_SOLVE` | `RT`, `CID` on the `cmd_SOLVE` |
| price subproblem (leaf or mid) | `PriceSubproblem` | `cmd_SETUP` | none |
| resource subproblem (projected onto `pf_Subprob_Module`) | `ResourceSubproblem` | `cmd_SETUP` | none |
| overall problem | *(no module exists)* | none | none |
| data collection | *(not passed to `attachCommands`)* | none | none |
| physical node | *(not passed to `attachCommands`)* | none | none |

This mirrors section 1 exactly: masters get 1a's pair, subproblems get 1b's
singleton, and everything else gets nothing, as in 1c and 1d.

### Why the options stay on the master only

`RT` (return-to service id) and `CID` (correlation id) are read in exactly one
place, `pf_Results_Gateway.cpp:309` and `:320`, reached from
`pf_RmpService_Solver_Manager.cpp:3502-3513`, which pulls them off
`m_RmpToSolve_ptr->getCommands()` -- the **RMP module's** command set -- when it
assembles the results envelope. `git grep -n '"RT"\|"CID"'` returns four lines
in total: the two that write them (`pf_ProblemGraph_Builder.cpp:152,156`) and
those two readers. No subproblem-side code reads either, so a subproblem that
stops carrying `cmd_SOLVE` loses nothing it was using.

### For the record: what `cmd_SOLVE` to a subproblem will mean

`cmd_SOLVE` addressed to a subproblem module is not meaningless -- it is a
**different feature**: standalone local solve, where a subproblem is asked to
solve its own block on its own and return the result, with no master and no
prices in the loop. That is what ruling N2's `return_local_results` scaffold
anticipates, and `pf_Globals.h:225` already reserves a related verb
(`cmd_OVERLOOK`, "For subprob: Ignore the rest of the problem. Just solve local
problem").

It is **out of scope for this pass**, and the table above is deliberately not
written to accommodate it. What this table encodes is the **pricing-topology
default**: the verb set implied by a boundary whose paradigm is
`price_directed` and whose binding is `dantzig_wolfe`. When standalone local
solve arrives it will arrive as a per-service option in the problem definition,
and the table gains a row keyed on that option -- not a change to this
default.

---

## 4. M4 -- is `attachCommands()` the only site?

**Yes**, for modules the generalized builder produces.

`git grep -n "setCommands\|addCommand(" -- '*.cpp'` yields three families:

1. **`pf_ProblemGraph_Builder.cpp:164-166`** -- the generalized builder. The
   only site that composes a verb set for a generalized module.
   `attachCommands` itself has exactly two callers, `:394` and `:422`
   (`git grep -n attachCommands`).
2. **`App.cpp:272,398,401,473`** -- the legacy demo path, section 1 above.
   Unreached when `--problem` is given (`App.cpp:86-88` returns first).
3. **The wire and service sides** -- `pf_GraphMap.cpp` (18 sites),
   `pf_RmpService_Rmp_Listener.cpp:241`, `pf_SubprobService_Subprob_Listener.cpp:202`,
   `pf_OpService_OverallProblem_Listener.cpp:490`, `pf_DecompApp.cpp:819,823`,
   `pf_SubprobService_Solver_Manager.cpp:1644,1922`, `pf_Heartbeat.cpp:180`,
   `pf_RegService_Commands_Listener.cpp:444`. These **reconstruct** a command
   set from a serialized module or mint an unrelated service-level command;
   none of them decides what verbs a submitted module carries. They are
   downstream of the wire, so they reproduce whatever section 3's table put on
   it.

`pf_Submit_Flow.cpp:551` is in family 3's spirit: it is the registry
`cmd_REQUEST`, per section 1e.

The single knob that could bypass the table is
`pf_ProblemGraph_BuildOptions::attachSetupAndSolveCommands`
(`pf_ProblemGraph_Builder.h:32`, default `true`), whose only non-default use
would be a caller setting it false. `git grep -n attachSetupAndSolveCommands`
finds one setter, `pf_Submit_Flow.cpp:1088`, which sets it **true**. Setting it
false suppresses all verbs on all modules -- the `--dry-run` shape -- and is
unaffected by this change.

---

## 5. What the change is

Inside `attachCommands()`, take the role as a parameter and build the verb set
from section 3's table instead of unconditionally building both verbs. The
`RT`/`CID` options follow the `cmd_SOLVE` they annotate, so they are attached
only where a `cmd_SOLVE` is.

Ownership is untouched: both call sites keep handing `pf_ProblemGraph` the
`unique_ptr`s and the module a `clone()`, exactly as Pass 5's memo
(`docs/design/pf_commands_ownership.md`, section 3b) established. A subproblem
module simply has one clone in its set instead of two, and the graph owns one
command for that module instead of two.

Verified by `tests/unit/pf_VerbAttachment_Tests.cpp`, which builds a
representative graph and asserts the attached set per module against this
table, and end-to-end by `tests/e2e/run_generalized.sh` (scenario `pf002g`).
