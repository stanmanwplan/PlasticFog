# pf_Commands ownership redesign, and the RMP module lifecycle

Pass 5, branch `harden/pass-5-durable-services`, against `5c3b725`.

This memo is the gate on Phase B2/B3. It maps the chosen design onto the
inventory that actually exists in the tree, names every site the design breaks,
and records the adjudication of the memo stop-rule.

**Stop-rule outcome: NOT triggered. Implementation may proceed.** The reasoning
is in section 5; it is the part of this memo most worth disagreeing with.

---

## 0. The defect being closed

`pf_Commands` holds `vector<pf_Command*>` and its destructor is empty
(`pf_Commands.cpp:14-17`). Copies -- and the API is built on copies, because
`setCommands(pf_Commands)` takes its argument **by value** at nine sites -- share
the raw pointers. So:

- every `pf_Command` reachable only through a `pf_Commands` leaks, once per
  module, once per iteration, forever;
- a deleting destructor would free the same `pf_Command` once per copy.

That second point is why the deleting-destructor "fix" has been proposed and
rejected three times, and it remains **prohibited**. This memo does not add a
deleting destructor to a shared-pointer container. It **removes the sharing**
first, which is what makes a defaulted destructor correct rather than fatal.

---

## 1. Inventory

Counts are from `git grep` on `5c3b725` (R1: `git grep`, never bare `grep` --
137 legacy sources are ISO-8859 encoded and bare `grep` silently matches
nothing in them).

### 1a. Holders -- classes with a by-value `pf_Commands m_Commands` member (10)

| Site | Class |
|---|---|
| `pf_Costs.h:80` | `pf_Costs` |
| `pf_DataCollection_Module.h:129` | `pf_DataCollection_Module` |
| `pf_Headlight_Manager.h:98` (removed by DEAD-1, B30; the by-value member at that line on `5c3b725`) | `pf_Headlight_Manager` |
| `pf_Headlight_Module.h:113` (removed by DEAD-2, B138) | `pf_Headlight_Module` |
| `pf_OverallProblem.h:128` | `pf_OverallProblem` |
| `pf_PhysicalNode_Module.h:72` | `pf_PhysicalNode_Module` |
| `pf_PhysicalNodes_Module.h:78` (removed by DEAD-2, B138) | `pf_PhysicalNodes_Module` |
| `pf_Prices.h:77` | `pf_Prices` |
| `pf_Rmp_Module.h:165` | `pf_Rmp_Module` |
| `pf_Subprob_Module.h:103` | `pf_Subprob_Module` |

The task brief cites `pf_Rmp_Module.h:163` and `pf_Subprob_Module.h:96`; the
members are actually at `:165` and `:103` on this revision. The brief's other
two citations (`pf_Costs.h:80`, `pf_Prices.h:77`) are exact. Noted so the drift
is not mistaken for a different member.

`pf_Headlight_Manager` (its header removed by DEAD-1, B30) held the member but
declared no `setCommands`/`getCommands` pair, so it was a holder and nothing more.

### 1b. `setCommands()` / `getCommands()` pairs (9 by-value pairs)

Every one takes `pf_Commands` **by value** and returns `pf_Commands` **by
value**:

| `setCommands` | `getCommands` |
|---|---|
| `pf_Costs.cpp:70` | `pf_Costs.cpp:75` |
| `pf_DataCollection_Module.cpp:74` | `pf_DataCollection_Module.cpp:79` |
| `pf_Headlight_Module.cpp:84` (removed by DEAD-2, B138) | `pf_Headlight_Module.cpp:89` |
| `pf_OverallProblem.cpp:70` | `pf_OverallProblem.cpp:75` |
| `pf_PhysicalNode_Module.cpp:64` | `pf_PhysicalNode_Module.cpp:69` |
| `pf_PhysicalNodes_Module.cpp:64` (removed by DEAD-2, B138) | `pf_PhysicalNodes_Module.cpp:69` |
| `pf_Prices.cpp:70` | `pf_Prices.cpp:75` |
| `pf_Rmp_Module.cpp:196` | `pf_Rmp_Module.cpp:201` |
| `pf_Subprob_Module.cpp:121` | `pf_Subprob_Module.cpp:126` |

Two further accessor families are **not** part of this set and are unaffected by
copy semantics:

- `pf_Commands`' own `setCommands(pf_Commands*)` / `setCommands(vector<pf_Command*>)`
  / `getCommands()` (`pf_Commands.cpp:29,36,43`);
- `pf_Utilize_Prices::setCommands(pf_Commands*)` / `getCommands()`
  (`pf_Utilize_Prices.cpp:30,35`), which stores a **pointer** to a caller-owned
  `pf_Commands` and never copies it.

### 1c. `addCommand()` call sites (37)

| File | Sites | Count |
|---|---|---|
| `pf_GraphMap.cpp` | 1255, 1277, 1316, 1432, 1454, 1493, 1615, 1637, 1675, 1787, 1809, 1847, 1959, 1981, 2019, 2143, 2165, 2203 | 18 |
| `App.cpp` | 272, 398, 401, 473 | 4 |
| `pf_DecompApp.cpp` | 819, 823 | 2 |
| `pf_ProblemGraph_Builder.cpp` | 160, 161 | 2 |
| `pf_SubprobService_Solver_Manager.cpp` | 1644, 1922 | 2 |
| `App_OverallProblem_Service.cpp` | 247 | 1 |
| `App_Rmp_Service.cpp` | 480 | 1 |
| `App_Subprob_Service.cpp` | 447 | 1 |
| `pf_Heartbeat.cpp` | 178 | 1 |
| `pf_RegService_Commands_Listener.cpp` | 444 | 1 |
| `pf_RmpService_Rmp_Listener.cpp` | 241 | 1 |
| `pf_Submit_Flow.cpp` | 550 | 1 |
| `pf_SubprobService_Subprob_Listener.cpp` | 202 | 1 |
| `tests/tools/pf_InjectStaleCosts.cpp` | 250 | 1 |

Of these, **33 already pass a freshly `new`-ed `pf_Command` that no caller ever
deletes**, and become correct and leak-free the moment `addCommand()` takes
ownership. The remaining **4 are conflicts** and are listed in section 3.

A repo-wide sweep for a `delete` applied to a `pf_Command` after it was added
found none. The only related deletes are `App.cpp:403` and `App.cpp:477`, which
delete the *container* after a by-value `setCommands` -- correct today only
because nothing owns anything, and correct under the new design because the
by-value `setCommands` has by then taken a deep copy.

### 1d. Sharing edges -- a `pf_Command*` from one `pf_Commands` inserted into another

There are none by direct re-insertion: no call site reads a pointer out of one
`pf_Commands` and `addCommand()`s it into a second. Sharing today arises only
through **copying**, and in exactly three shapes:

1. **One-to-many module fan-out.** `App.cpp:473-476` builds one
   `commands_Subprob_ptr` and hands it to three `pf_Subprob_Module`s by value.
   Today all three share one `pf_Command`; under deep copy each gets its own.
   Nothing mutates any of them afterwards -- they are published immediately --
   so the copies are indistinguishable from the shared object.
2. **Holder -> temporary -> caller.** Every `getCommands()` returns a by-value
   `pf_Commands` whose raw pointers alias the holder's. This is the shape that
   produces the dangling-temporary conflict in section 3d.
3. **Borrowed-from-`unique_ptr`.** `pf_ProblemGraph_Builder.cpp:160-161`; see
   section 3b.

---

## 2. The adopted design

Chosen, not proposed. This memo's job was mapping and conflict-finding.

- **`pf_Command` gains `clone()`** -- a deep copy of the command id and its
  option vector -- and is otherwise unchanged.

  Note for the implementer: `pf_Command` also carries
  `pfCmd_ns::pfCmd* m_Cmd_ptr = new pfCmd_ns::pfCmd` (`pf_Command.h:85`) and
  `~pf_Command` is empty (`pf_Command.cpp:13-16`), so every `pf_Command` already
  leaks one `pfCmd`. `clone()` must give the copy its **own** `m_Cmd_ptr` and
  copy the pointee's value, never share the pointer. That keeps clone-count and
  leak-count in step with construction-count -- i.e. it neither fixes nor worsens
  that pre-existing leak, which is out of scope for this pass.

- **`pf_Commands`' container becomes `std::vector<std::unique_ptr<pf_Command>>`.**
  - `addCommand(pf_Command*)` **takes ownership**, documented at the
    declaration.
  - Copy constructor and copy assignment **deep clone** every element.
  - Move construction/assignment defaulted.
  - Destructor defaulted -- safe *precisely because* copies no longer share.
  - `getCommands()` keeps returning `vector<pf_Command*>`, built from `.get()`.
    It is a **non-owning view**, valid for as long as the `pf_Commands` it came
    from. This is what preserves source compatibility at the ~90 read sites.
  - `deleteCommand()` / `clearCommands()` / `reset()` now free what they drop.

- **`setCommands(pf_Commands)` by value deep-copies.** Semantics preserved,
  leaks gone, double-free impossible.

### Why `getCommands()` is not changed to return a reference

Returning `const pf_Commands&` from the nine holders would remove a deep copy
per call and would make section 3d's conflict impossible by construction. It is
deliberately **not** done here: it changes nine legacy headers' signatures for a
correctness problem that two local edits already close, and this pass has to
keep its blast radius on legacy files small enough to verify byte-wise. Recorded
as a follow-on, not as a silent omission.

The cost of not doing it is real but bounded: publish loops such as
`pf_Costs.cpp:97-113` evaluate `m_Commands.getCommands()` once per loop
condition and once per field, so each now deep-copies a 1-3 element command set
instead of copying a pointer vector. Every such use is a single full expression,
so all are **correct**; they are merely wasteful. Measured effect on the pf001 /
pf002 solves is below noise (section 7).

---

## 3. Conflicts -- sites the design breaks, and their conversions

These four must be converted **in the same change** as `pf_Commands`, or the
build is memory-unsafe.

### 3a. Three `addCommand(&stackObject)` sites -- would delete a stack address

| Site | Object |
|---|---|
| `pf_Heartbeat.cpp:178` | `pf_Command heartbeatCommand;` (`:173`), rebuilt every heartbeat on the heartbeat thread |
| `pf_RegService_Commands_Listener.cpp:444` | `pf_Command_Utilize`, a local in the `cmd_REQUEST` arm |
| `pf_Submit_Flow.cpp:550` | `request`, a local in the registry-query builder |

Under "addCommand takes ownership" a `unique_ptr` would run `delete` on an
automatic object. That is undefined behavior and, on this allocator, heap
corruption at the next free.

**Conversion:** pass a heap clone -- `commands.addCommand(local.clone());` -- and
leave the local as an automatic object with its normal lifetime. This is the
smallest edit that is also obviously correct at the call site, and it keeps each
site's existing "build it, then publish it" shape intact.

### 3b. `pf_ProblemGraph_Builder.cpp:160-161` -- co-ownership with `pf_ProblemGraph`

```cpp
auto setup = std::make_unique<pf_Command>();
...
pf_Commands commands;
commands.addCommand(setup.get());          // would take ownership
commands.addCommand(solve.get());          // would take ownership
module.setCommands(commands);
output.commands.push_back(std::move(setup));   // pf_ProblemGraph also owns
output.commands.push_back(std::move(solve));
```

`pf_ProblemGraph::commands` is a `vector<unique_ptr<pf_Command>>` that owns
these objects. Letting `pf_Commands` take ownership of the same pointers is a
straight double free.

**Conversion:** `commands.addCommand(setup->clone());` (and likewise `solve`).
`pf_Commands` then owns clones, `pf_ProblemGraph` keeps owning the originals
through its `unique_ptr`s, and neither co-owns the other's objects.

This is the schema-layer interaction check the brief required, and the answer
is: **`pf_ProblemGraph`'s `unique_ptr` ownership is preserved untouched.** Its
move-assignment ordering comment (`pf_ProblemGraph_Builder.cpp:186-195`, which
clears the graph first because the graph stores raw pointers into the module
owners) is unaffected -- no `pf_Commands` participates in that ordering.

### 3c. `tests/tools/pf_InjectStaleCosts.cpp:250` -- already correct

`cmdUtil_ptr = new pf_Command` then `cmdsUtil.addCommand(cmdUtil_ptr)`, never
deleted by the caller. No conversion; listed only so the sweep is complete. The
tool builds only under `-DPF_BUILD_TEST_TOOLS=ON`.

### 3d. Two dangling-temporary sites -- the most dangerous conversion

```cpp
// pf_RmpService_Solver_Manager.cpp:3270
const vector<pf_Command*> commands = rmpToSolve_ptr->getCommands().getCommands();
// pf_SubprobService_Solver_Manager.cpp:2040
const vector<pf_Command*> commands = subprobToSolve_ptr->getCommands().getCommands();
```

`getCommands()` returns a `pf_Commands` **temporary**. `.getCommands()` on it
returns raw pointers into that temporary, which is destroyed at the end of the
full expression. Today the temporary owns nothing, so the pointers stay valid by
accident. Under deep-copy ownership the temporary owns clones and destroys them
on the same line -- **every pointer in `commands` dangles before first use.**

This is a use-after-free that the redesign *introduces*, it is not caught by the
type system, and both sites sit directly on the solve path.

**Conversion** (the brief's "clone-on-store"): bind the temporary to a named
value that outlives the loop, then take the view from it.

```cpp
pf_Commands commands = rmpToSolve_ptr->getCommands();          // owns its clones
const vector<pf_Command*> commandViews = commands.getCommands(); // view into `commands`
```

The chained-but-not-stored uses of the same pattern are **safe** and are left
alone: `pf_GraphMap.cpp:2619-2906`, `pf_OpService_OverallProblem_Listener.cpp:417,494`,
`pf_GraphMap.cpp:377`. Each is a single full expression, so the temporary
outlives the dereference.

Also safe, and left alone: `pf_RmpService_Solver_Manager.cpp:2600,3176,3348`,
which already store the temporary by value (`pf_Commands commands = ...`) before
using it, and `pf_Results_Gateway.cpp:39`, whose `pf_Commands&` parameter means
the view aliases a caller-owned object.

---

## 4. `pf_GraphMap`'s command-option round trip

Required interaction check, and the one that most nearly triggered the
stop-rule.

The `.gmap` parser inserts a command and **then** mutates it:

```
// pf_GraphMap.cpp:1242-1245 (the code's own comment)
// Note: If command options follow in the module line, those will simply be added
// to the instance pointed to by the pf_Command pointer (without further
// modification to the pf_Commands instance).
```

so the sequence per module line is:

1. `pfCommands_ptr = new pf_Commands`
2. `pfCommand_ptr = new pf_Command; pfCommand_ptr->setCmd(...); pfCommands_ptr->addCommand(pfCommand_ptr);`
3. zero or more `pfCommand_ptr->addCmdOption(...)` -- **after** insertion
   (`:1332, 1509, 1691, 1863, 2035, 2219`)
4. at `@em`: `pfRmp_ptr->setCommands(*pfCommands_ptr);` -- the by-value copy
5. `pfCommand_ptr = nullptr; pfCommands_ptr = nullptr;` -- pointers dropped,
   nothing deleted (confirmed: `pf_GraphMap.cpp` contains no `delete` of a
   command or a command container)

Under the new design this round trip is **preserved exactly**:

- step 2 transfers ownership without moving the object, so the raw
  `pfCommand_ptr` retained by the parser still addresses the owned command and
  step 3's mutations still land on it;
- step 4 deep-copies **after** all mutation is complete, so the module receives
  the fully-populated commands -- the copy is never taken mid-parse;
- step 5 becomes a smaller leak rather than a larger one: today it leaks the
  container *and* every command; afterwards the container still leaks (the
  parser drops it without `delete`) and takes its owned commands with it. Not
  worsened, not fixed here. Recorded as a follow-on: with ownership in place,
  `delete pfCommands_ptr;` at those six sites becomes both safe and correct,
  which it is not today.

---

## 5. Stop-rule adjudication

> *if the sweep finds a sharing edge that deep-copy semantics would break
> behaviourally (a site that RELIES on two pf_Commands seeing one mutated
> pf_Command), document it, mark AMBER, stop before editing.*

**Not triggered.** The sweep found exactly one mutate-after-insert pattern --
`pf_GraphMap`, section 4 -- and it is *not* the prohibited shape:

- the prohibited shape is **two `pf_Commands` sharing one `pf_Command`**, where
  a mutation through one must be visible through the other;
- `pf_GraphMap` has **one** `pf_Commands`, mutated through a raw pointer the
  parser still holds, and the only copy is taken afterwards.

Ownership transfer does not relocate the object, so a retained raw pointer keeps
working; only *copying* would break this, and the copy is downstream of the last
mutation. No other site mutates a `pf_Command` after handing it to a
`pf_Commands`: at `pf_Heartbeat.cpp:174-178`,
`pf_RegService_Commands_Listener.cpp:434-444`, `pf_Submit_Flow.cpp:545-550`,
`App.cpp:395-401` and `pf_DecompApp.cpp:817-823`, every `setCmd` /
`addCmdOption` precedes its own `addCommand`.

The one-to-many fan-out at `App.cpp:473-476` changes representation (three
independent copies instead of three aliases) but not behavior, because the
three modules are published without further mutation.

---

## 6. RMP module lifecycle (Phase B3)

Recorded here, before implementation, as the brief requires.

Today `App_Rmp_Service.cpp:530` breaks out of the main loop after one
`manage()`, so a second submission needs a restarted constellation. The loop
becomes durable: it runs until `g_StopRequested`, handing each arriving module
to `manage()`.

**Ownership across the handoff:**

| Stage | Owner |
|---|---|
| `pf_RmpService_Rmp_Listener.cpp:113` `new pf_Rmp_Module` | listener, transiently |
| handed to `pf_Utilize_Rmp`, collected by the main loop | in flight |
| `pf_RmpService_Solver_Manager::manage()` | **manager takes ownership on receipt** |
| retained as `m_RmpToSolve_ptr` across iterations | manager |
| service shutdown | manager deletes the current module |

**Rules implemented:**

1. The manager **adopts** each module it is handed and retains it as
   `m_RmpToSolve_ptr`. `publishOverallResults` (`:3335-3348`) reads the module
   after the solve, so it must stay alive past `manage()`'s return -- which is
   exactly why the previous module cannot be freed at the point the next one
   arrives without a quiescence check.
2. Re-entry on the **same** module is the state machine's business, not the
   loop's: `st_COMPLETED` re-entry reruns `cmd_SOLVE`, and the
   `cmd_UPDATE` + rerun path applies updates. The loop does not special-case it.
3. When a **new** module arrives, the previously adopted module is retired --
   deleted -- only once the machine is quiescent (`st_COMPLETED` or `st_NONE`),
   **never mid-solve**. Retirement is by object identity, not by id: the
   listener `new`s a module per sample, so a resubmission carrying the *same*
   id is still a distinct object and the previous one must still be freed or it
   leaks. The id is logged on the transition because an id *change* is the
   operationally interesting case; it is not what triggers the free.
4. A module arriving while the machine is mid-solve **for the same id** follows
   the CSV's queue/deferred rules. Today's demo never produces this, so it is
   covered by a state-machine unit case rather than end-to-end, per the brief.
5. On shutdown the manager deletes the current module.
6. **SEAM-1b (X2): no DDS callback reads a module.** The child-status hook
   (`onChildStatusArrived()`, a DDS thread) needs only which block a child
   service prices, so it reads that from the manager's `pf_Shared` slot
   `m_ServiceToBlock` -- an immutable copy of the current module's solve-start
   snapshot, published by `publishServiceToBlock()` at every adoption and every
   time the snapshot is taken -- loading it once and working on its copy.
   `releaseModules()` stores null in the slot BEFORE deleting any module, so the
   retire in rule 3 and the delete in rule 5 free nothing a callback can still
   read (docs/design/shared_object_rule.md). Before SEAM-1b the hook copied the
   map out of `m_RmpToSolve_ptr` itself, and TSan reported that copy against
   `~pf_Rmp_Module` under `releaseModules()` on W1.

`App.cpp:383` sets the RMP module id to `67584932 + iterations` with
`iterations` starting at 0 in each process, so two sequential `pf_App` runs
submit the **same** id. The reuse regression (B4) therefore exercises rule 3's
same-id arm; the differing-id arm is covered by unit test.

**Also in scope:** the trailing `usleep` at `App_Rmp_Service.cpp:541-546`
becomes dead once the `break` is removed -- control returns to the top of the
outer loop and immediately re-enters the inner wait, which already sleeps 2 ms
per turn -- so it is removed with it. The Subprob side's event loop was made
durable in Pass 2 and is re-checked for residual one-shot behavior.

---

## 7. Verification plan

- `tests/unit/pf_Commands_Tests.cpp` (under `PF_BUILD_UNIT_TESTS`):
  construct/copy/assign/destroy churn at 1e5 iterations with option payloads,
  plus deep-copy independence (mutate the copy, assert the original is
  unchanged). The header records the valgrind invocation that serves as the
  manual leak check.
- Full `ctest`, then the five end-to-end runs: pf001 strict, pf002 strict,
  pf002 `--degrade sub2 --degrade-mode pre-solve`, pf002 `--omit sub2
  --mode unavailable`, and `run_reuse.sh`.
- Objective/participation/overlap assertions are unchanged, so a deep-copy
  regression in the command path shows up as a wrong objective or a missing
  reply rather than as a silent leak.

---

## 8. Measured outcome, and the half of the leak this pass does NOT close

Recorded after implementation, because the number changes how the result should
be read.

`pf_Commands_Tests` runs 1e5 churn iterations constructing ~9 `pf_Command`
objects each -- about 900,000 commands. Peak RSS: **236 MB**, in 0.86 s.

That is not a regression and it is not the shared-element defect returning. It
is the **pre-existing `pfCmd` payload leak**, and the arithmetic identifies it
unambiguously: 900,000 leaked `pfCmd` records at roughly 250 bytes each (an int
plus an `opts` vector holding two or three heap string pairs) is ~225 MB.

So the accurate statement of what this pass achieved is:

| Per `pf_Command` | Before Pass 5 | After Pass 5 |
|---|---|---|
| the `pf_Command` shell | leaked | **freed** |
| its `pfCmd` payload (`m_Cmd_ptr`) | leaked | still leaked |

The shell is ~40 bytes; the payload carries the command id and every option, and
is the larger part. **Pass 5 closes the ownership defect -- no sharing, no double
free, deterministic destruction -- but only a minority of the leaked bytes.**
Claiming "the command leak is fixed" without this table would be false.

### Why it was left, and what closing it takes

The brief specifies that `pf_Command` "gains a `clone()` ... and stays otherwise
as-is", so its destructor was not touched. That constraint is respected here
rather than quietly reinterpreted.

The follow-on is small and, unusually, provably safe -- the sweep that would
normally make this risky comes out clean:

- `m_Cmd_ptr` is allocated exactly once, in the member initializer
  (`pf_Command.h:85`), and **never escapes**: `setCmdAndOpt()` and
  `getCmdAndOpt()`, the only two functions that could hand it in or out, have
  **zero callers** in the entire tree (definitions and declarations only). So no
  external code installs a pointer it owns, and none retains one.
- The only by-value copy of a `pf_Command` anywhere is `assignCommand`'s
  parameter (`pf_Command.h:137`), and `assignCommand` itself has **zero
  callers** -- it is dead code.

Closing it therefore takes: `~pf_Command()` deleting `m_Cmd_ptr`, plus a
deep-copying copy constructor and copy assignment on `pf_Command` so the
`assignCommand` by-value parameter (and any future copy) cannot double free.
`clone()` already does exactly that deep copy and would be the implementation.

This is left for human approval precisely because it changes a legacy class the
brief scoped out, not because it is unclear.

---

## 9. What the durable service actually required (written after B3/B4)

Section 6 described the module lifecycle as the whole of the work. It was not.
Removing the one-shot `break` made the RMP service *reach* a second submission,
and reaching it exposed **five further defects**, each of which independently
prevented a second solve. All five were latent before this pass and none was
reachable while the service was one-shot -- which is the honest summary of what
"the RMP is one-shot" had been hiding.

They are listed in the order they were hit, because each only became visible
once the one before it was fixed.

### 9.1 A second `pf_App` crashed with SIGSEGV

`pf_AppService_Commands_Listener.cpp:120` dereferenced `m_pfUtilize_ptr`
unconditionally, while the sibling `m_UtilizeGate_ptr` was guarded at `:157`.
The Register service publishes its UTILIZE reply on a **TRANSIENT_LOCAL**
writer, so a second app is handed the first app's reply as durable history --
delivered synchronously **inside `create_datareader()`**, which `App.cpp` calls
long before `setUtilize()` at `:279`. Null at that instant, every time.

Fixed by guarding the pointer and dropping the sample: it belongs to a previous
process's request, and the reply to this process's own request arrives later on
the same reader, by which time the wiring is complete.

SEAM-1b (AF-004): a reply that arrives AFTER the wiring -- the previous app's
durable one, or a re-query's under `--wait-services` -- used to overwrite
`pf_Utilize::m_UtilizeMap` in place on the DDS thread while `resolveQueries()`
copied it on main (TSan row K15, 7 reports per V10 run). The map is now held
through a `pf_Shared` slot: the listener stores each reply as a new immutable
map, and every reader loads once and reads its copy
(docs/design/shared_object_rule.md).

### 9.2 The RMP machine rejected the second `cmd_SETUP`

`state=st_COMPLETED; trigger=cmd_SETUP` -> `state.command_rejected`. `cmd_SETUP`
has exactly one CSV row and it leaves `st_NONE`.

Fixed in `manage()` by composing the machine's own
`st_COMPLETED --cmd_HALT--> st_NONE` transition before applying a module that
carries `cmd_SETUP`. Gated on `cmd_SETUP` specifically, because the other two
`st_COMPLETED` rows -- `cmd_SOLVE`/`rerun_previous_problem` and
`cmd_UPDATE`/`update_previous_problem_and_rerun` -- exist to reuse the very
problem a halt would discard.

### 9.3 `isQuiescent()` deadlocked the solver thread

The section 6 quiescence guard took `m_MachineMutex`. `setupRmp()` is called
from the `setup_successful` **guard resolver**, which `pf_SolverStateMachine`
invokes from inside `dispatchCommand()` while `dispatchAndApply()` holds that
mutex. Non-recursive, so the thread blocked on itself: the service hung with the
main thread in `futex_wait_queue` and no further output.

Fixed by making `isQuiescent()` a lock-free read of the atomic state. Reading
pre-transition is also the semantics the call site wants.

### 9.4 The decomposition application was built once and reused forever

`pf_DecompApp` was created under `if (m_DecompApp_ptr == nullptr)` and never
rebuilt, so on a second submission it still held pf001's `initializeApp()` model
while `setupRmp()` had just regenerated `Pf.mps` for pf002 -- and its `setRmp()`
pointer addressed the module the retirement had just deleted.

Fixed by retiring the application on every `cmd_SETUP` and building a fresh one.

**The old application is abandoned, not freed, and that is a knowing trade.**
`~DecompApp` frees `m_objective`, `m_modelR` and `m_modelC`, some of which DIP
has already released through the `DecompAlgoPC` built over the app and destroyed
at the end of the previous `dipSolver()`. Deleting aborts the process with
`double free or corruption (!prev)` -- measured, not predicted. Untangling that
means changing DIP's ownership, which R6 puts out of bounds.

Cost: one abandoned `pf_DecompApp` per **submission**, not per solve iteration.
Bounded per campaign, unbounded over a very long-lived service. This is the
sharpest remaining edge in the pass and the one most deserving a follow-on.

**Closed by COL0-F2b (C0-019).** What freed the members first was our own
`dipSolver()`'s `std::vector<DecompApp>` copies, not DIP (COL0-F2 measured it);
the copies are gone, the reply table is reached through a slot, and every
retirement now deletes the application (docs/design/mid_node_runtime.md s5,
docs/design/shared_object_rule.md s3).

### 9.5 The subproblem services had the same two defects

Symmetrically, and both silent rather than loud -- which is worse:

- **`cmd_SETUP` rejected** from `st_WAITING_REDUCED_COSTS`, so the second
  submission's module was refused and the service simply stopped taking part.
  Fixed with the same halt-to-idle composition; `cmd_HALT` is legal from *every*
  subproblem state.
- **The stale-price watermark carried across campaigns.** A new campaign
  restarts the RMP's iteration counter, so `got_iteration=3` against
  `last_accepted_iteration=15` made every one of the new campaign's price sets
  look stale and they were discarded. Fixed by clearing the watermark at the
  campaign boundary only, which leaves the within-campaign stale guard (Pass 1)
  exactly as strong as it was.

  `m_LastIter`'s own header note said it was confined to one thread and that
  "adding a second toucher means adding a mutex with it". The reset *is* that
  second toucher, so it brought the mutex with it rather than ignoring the note.

Both failure modes would have presented as a "degraded" run -- the RMP prices
the unanswered blocks locally with CBC and still reaches a plausible objective.
`run_reuse.sh` therefore asserts an **empty** degradation record on both
submissions, not just the objective; without that, 9.5 would have passed as a
green reuse while no subproblem service took part in the second solve.

---

## 10. Pass 5b -- the payload half, closed

Appended by Pass 5b (branch `harden/pass-5b-generalized-path`, against
`b3dc9dc`). Sections 0-9 above are Pass 5's record and stand unchanged; this
section records what happened to the follow-on section 8 left open, and why the
"left for human approval" caveat no longer applies.

**Authorization.** Pass 5b's brief carves `pf_Command`/`pf_Commands` ownership
IN scope explicitly, on the reasoning section 8 gives: removing the sharing is
what makes payload ownership safe, and Pass 5 removed the sharing.

**The gate was re-run before anything was touched**, because section 8's
argument rests entirely on a zero-caller claim and a claim like that expires.
`git grep` over the whole tree for `setCmdAndOpt`, `getCmdAndOpt` and
`assignCommand` still returns definitions, declarations and this memo's own
prose -- no call site anywhere. So the escape hatches were still closed and the
work could proceed.

**What changed:**

| Site | Change |
|---|---|
| `pf_Command.cpp` `~pf_Command()` | `delete m_Cmd_ptr; m_Cmd_ptr = nullptr;` |
| `pf_Command.h` / `.cpp` | deep-copying copy constructor and copy assignment, both delegating to one private `copyFrom()` |
| `pf_Command.cpp` `clone()` | now `return new pf_Command(*this);` -- one deep-copy implementation instead of two that could drift |
| `pf_Command.h` / `.cpp` | `setCmdAndOpt()` and `getCmdAndOpt()` **removed** |

Removal rather than privatization: a private member function with no caller is
dead code that still has to be read and reasoned about, whereas an absent one
cannot install a caller-owned payload or hand the owned one out at all. The
header carries a comment naming both, so the removal is discoverable by anyone
who goes looking for them.

**The construction-site re-audit section B4b required** found nothing to
convert. `m_Cmd_ptr` is allocated in exactly one place, the member initializer,
and with both hatches gone there is no longer any way to install a different
one -- so no `pf_Command` can hold a stack `pfCmd` address, and the four stack
`pf_Command` locals in the tree (`pf_Heartbeat.cpp:173`,
`pf_RegService_Commands_Listener.cpp:106`, `pf_Submit_Flow.cpp:512`,
`tests/unit/pf_Commands_Tests.cpp:248`) simply free their own payloads at scope
exit. Those three production sites are the ones Pass 5 converted to
`addCommand(local.clone())`, and that conversion is exactly what keeps them
correct now: the container owns a heap clone, the local owns itself.

**Section 8's table, completed:**

| Per `pf_Command` | Before Pass 5 | After Pass 5 | After Pass 5b |
|---|---|---|---|
| the `pf_Command` shell | leaked | **freed** | **freed** |
| its `pfCmd` payload (`m_Cmd_ptr`) | leaked | still leaked | **freed** |

**Measured.** `pf_Commands_Tests` peak RSS, same binary, same 1e5-iteration
container churn:

| | Peak RSS |
|---|---|
| Pass 5 (section 8) | **236 MB** |
| Pass 5b | **29 MB** |

and the Pass 5b figure is for a binary that also runs a *new* 1e5-iteration
`pf_Command`-level churn first, so the comparison understates the change rather
than flattering it. The arithmetic section 8 used to attribute the 236 MB to
the payloads is what predicted this, and the measurement agrees with it.

**Where it is NOT visible, stated plainly.** `tests/e2e/run_reuse.sh` now
records the RMP's `VmHWM`/`VmRSS` after each campaign. Across a two-campaign
reuse run the numbers are ~85 MB and the before/after difference sits inside
run-to-run variance. That is the expected result, not a disappointing one: an
RMP handling a handful of commands per campaign leaks payloads measured in
kilobytes against a working set dominated by the DIP model. The unit-test
figure is where a per-command leak is observable, and it is where it was
observed. The RMP numbers are reported so the claim stays bounded.

**Verified by** the payload-lifetime matrices added to
`tests/unit/pf_Commands_Tests.cpp` (construct/clone/destroy,
clone-then-destroy-original including the copy-constructor and
copy-assignment forms, self-assignment, and container-of-clones teardown in
both orders), the full `ctest` suite, and the five end-to-end lanes.

**Still open, unchanged by this pass:** `pf_GraphMap`'s six sites drop a
`pf_Commands` container without deleting it (section 4, step 5). With ownership
now complete a `delete pfCommands_ptr;` there is both safe and correct, and it
would take the owned commands and their payloads with it. It is a different
file and a different blast radius, so it stays a follow-on.

---

## 11. A command's correlation, and the match before it is published (results1)

Queue row 19.B13 (SY-009, DQ-003, B86). Two rules about a control command's
lifetime, recorded here because this memo owns what a `PF_COMMANDS` sample is
and how long its parts live.

**The correlation lives with the command.** `pf_App --command` stamps its
command `CID=<campaign CID>.cmd-<commandId>`; the id names the campaign it
addresses. A master applying the command (`applyControlCommand()`) keeps that
id for THIS command's acknowledgment only: `m_LastCorrelationId` is cleared
and set per command, read by `publishLifecycleStatus()` alone. Every campaign
record -- the relay, the substitution, the mid's failure, the stale revision --
takes the correlation of the module in flight. Until results1 the first command
to a master left its id on every later record of that service, and the
application dropped those records as another campaign's.

**The client waits for the match before it publishes.** The target answers with
ONE sample on a VOLATILE status writer (a `request_results` with one envelope),
so `runCommand` creates its return readers and then waits, bounded by the
command's own `--wait`, until as many participants as the snapshot places
services are matched both ways (their status writer with this reader, this
commands writer with their reader) and, for `request_results`, the results
reader has a matched writer in as many participants as the snapshot places
masters. Only then does it publish; `command.no_match` (exit 6) when the match
never comes. The supervisor probe's two-sided wait (SEAM-1a) is the precedent;
the difference is that a participant cannot be named by service id without a
QoS change, so the test is a count of participants matched both ways. The QoS
is untouched.

## 12. The master as a sender of pause and resume (pause1, D11)

Queue row 19.B16b (B90). A pause addressed to a master pauses its subtree, so an
RMP service now SENDS `cmd_PAUSE` and `cmd_RESUME` as well as `cmd_ABANDON`
(window1, W-6): on the `PF_COMMANDS` writer it created at startup for its
registration and heartbeat (`setCommandsWriter()`; no new writer, no new entity,
no QoS change, no new sample type or IDL field). Each relayed verb is its own
`pf_Commands` of one `pf_Command` -- built by value in
`pf_RmpService_Solver_Manager.cpp` (`pfRelayToSubtree()`), `setCmd(verb)`,
`addCmdOption("CID", <the pause's correlation>)`, `setRecipient(<child's
service id>)` -- owned by that local `pf_Commands` and freed when it goes out of
scope after `publish()`, exactly the ownership `makeAbandon()` gives an abandon.
The child cannot tell a relay from the client's command and need not: it takes
the verb it already takes and acknowledges it the ordinary way, under the
relay's `CID`. The relaying master's own acknowledgment (`publishLifecycleStatus()`,
`m_LastCorrelationId`) is unchanged; the relay reads the correlation the
master kept when it applied the pause (and, at a resume, the resume's own).

