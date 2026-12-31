# The shared-object rule (`pf_Shared<T>`)

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The tree's record of the rule the seams memo set for S2, the DDS thread against
main (seamd s2, owner ruling Q1), as SEAM-1b landed it. Code: `pf_Shared.h`
(header-only); unit test: `tests/unit/pf_Shared_Tests.cpp` (ctest `pf_Shared`,
also run under the TSan tree: 0 reports).

## 1. The problem

Four objects in this tree were shared by raw pointer between a DDS listener
thread and the main thread, and the code guessed which of the two was done with
the object first:

| object | the listener | main | failure |
|---|---|---|---|
| `pf_Utilize`'s map (pf_App) | writes it (`setUtilizeMap`, the UTILIZE reply) | reads it (`resolveQueries`), owns it | AF-004: TSan row K15, a write during a read |
| the RMP's module map (`getAssociatedSubprobsBlocksSnapshot`) | copies it (`blockForChildService`, from the child-status hook) | deletes the module (`releaseModules`, a retire at quiescence) | X2: the copy of a map being destroyed |
| `pf_Utilize_ReducedCosts` (subproblem) | writes the reduced-cost mailbox | reads it on the solve, owns it, never frees it | C0-018: cannot be freed while DDS is up -- CLOSED (COL0-F2b) |
| `pf_ReplyTable` inside the RMP's `pf_DecompApp` | reads and marks | arms, drains, and wants to delete the app at retire | C0-019 (ii): a delete would be a use-after-free -- CLOSED (COL0-F2b) |

## 2. The rule

An object a DDS callback reaches is held through ONE slot type, `pf_Shared<T>`:
a `std::shared_ptr<T>` that is replaced and read atomically. The tree compiles as
C++17 (no `CMAKE_CXX_STANDARD`; `cxx_std_17` on the targets that name one; g++
13's default `gnu++17`), so the member is read and written only through
`std::atomic_load` / `std::atomic_store`. C++20's
`std::atomic<std::shared_ptr<T>>` is the same contract.

THE CONTRACT (the header's comment says the same):

- `load()` returns the current pointer: a copy that keeps the object alive for as
  long as the caller holds it.
- `store(p)` replaces it; `store(nullptr)` retires it.
- A DDS callback loads the slot ONCE and works on the copy it got. It never
  dereferences the slot twice, so one callback never sees two objects.
- Main replaces or retires the object by storing a new pointer or null, never by
  deleting it. The old object dies when its last holder -- the slot or a
  callback's copy -- lets go.
- Nothing is mutated in place across the seam. A writer publishes a NEW value,
  which is why `T` is normally `const`. A state object both sides must mutate
  keeps its own mutex; the slot then decides only its lifetime.

WHAT THE RULE FORBIDS: a raw pointer to a slotted object crossing a DDS callback;
a callback that dereferences a slot twice; a listener mutating in place an object
main reads; a delete of an object a callback may have loaded.

WHAT IT DOES NOT TOUCH: OpenDDS's own objects (the entities are deleted by the
participant's teardown, in the order the participant requires, and the reader
and writer wrappers and everything else that references an entity are freed
only after it -- docs/design/dds_teardown.md, COL0-F2c), the state machine,
and any decision.

## 3. The faces done (SEAM-1b; COL0-F2b)

**AF-004, `pf_Utilize`'s map.** `pf_Utilize` holds the reply as
`pf_Shared<const unordered_multimap<string, unsigned long long>>`, seeded with an
empty map so a load is never null. The commands listener builds each reply in a
local map and `setUtilizeMap()` stores it as a NEW immutable map;
`getUtilizeMap()` returns the loaded `shared_ptr`. `resolveQueries()` loads once
and reads that copy, so a later reply -- its `--wait-services` loop re-queries,
and the Register service's TRANSIENT_LOCAL writer hands a new app the previous
app's reply as durable history -- replaces the slot's map and never the one being
read. The legacy path in `App.cpp` loads once after its registry gate. The
ownership of `pf_Utilize` itself was left to C0-018 (main owned it and did not
free it at exit) until COL0-F2b, below. The listener's write is one
assignment, not two halves, so no hold inside the callback can widen this
window: `hold_callback_ms` has no site here. Paradigm-independent: the UTILIZE reply and `resolveQueries()` are the
client side of every submission, price or resource.

**X2, the RMP's module map.** The DDS thread reads only the block-for-child-service
map, never a module. The manager holds that map as
`pf_Shared<const std::unordered_map<unsigned long long, int>> m_ServiceToBlock`,
an immutable copy of the current module's solve-start snapshot:

| who | thread | what |
|---|---|---|
| `publishServiceToBlock()` from `setupRmp()`, after the adoption | service main | stores the adopted module's snapshot |
| `publishServiceToBlock()` from `pf_DecompApp::solveRelaxedAll()` and from `onChildLifecycleStatus()`, right after `snapshotAssociatedSubprobsBlocks()` | campaign (DIP or Benders collector, main at a mid) | stores the fresh snapshot |
| `releaseModules()` | service main, at shutdown | stores null BEFORE deleting any module |
| `onChildStatusArrived()` | DDS | loads ONCE, then (under `hold_callback_ms`) holds, then looks the child up in its copy |
| `blockForChildService()` | DDS or campaign | loads once and looks up |

A retire at a resubmission (`setupRmp()`, at quiescence) and the frees at
shutdown (`releaseModules()`) therefore delete nothing a callback can still read:
a callback that loaded the slot holds its own copy of the map. The module map is
the RMP's on both paradigms; on the resource path the children are also matched
through `resourceChildForService()` (the Benders configuration, not a module),
and a resource master's DDS callbacks (`onResourceResponse()`,
`onResourceChildFailureArrived()`, `onResourceChildPauseArrived()`) never read a
module. A mid is a master to its own children, so its master face publishes and
loads the slot exactly as a root does; its child face reads no module map.

**C0-019 (ii), the DIP application's reply table (COL0-F2b).** The application
owns its `pf_ReplyTable` as a `std::shared_ptr`, and the RMP manager publishes
that same pointer in ONE slot, `pf_Shared<pf_ReplyTable> m_ReplyTable`. `T` is not
const: the table is a state object both sides mutate, and it keeps its own mutex;
the slot decides only its lifetime.

| who | thread | what |
|---|---|---|
| `setupRmp()` (root) / `runMidInnerCampaign()` (mid), right after the application is built | service main | stores the new application's table |
| `retireDecompApp()` from `setupRmp()`, from `runMidInnerCampaign()` and from `releaseModules()` | service main | stores null FIRST, clears the campaign's state (echo guard, pause promotions, infeasible claims), then DELETES the application |
| `pf_SubprobSolution_Listener::on_data_available()` | DDS | loads ONCE per sample (`getReplyTable()`), routes the reply into its copy; null or inactive rejects the reply as answering no outstanding request (seams2, S-1: the single mailbox is deleted) |
| `onChildStatusArrived()` | DDS | loads ONCE at entry, beside the X2 map, before the `hold_callback_ms` hold |
| `onChildLifecycleStatus()` (from `pumpChildStatuses()`) | campaign (main) | loads once in the branch that matches |

The delete is safe from the solver side by construction: the campaign runs on
main (`dipSolver()` blocks inside `actionBeginRmpSolve()` / `runMidInnerCampaign()`,
and `DecompAuto()` deletes the algorithm it built before it returns), and every
retire site runs on main after that. It is safe from the DDS side because no
callback reaches any other member of the application: the two callbacks touch the
table and the X2 map only (the resource path's `pf_ResponseTable` is the
manager's, not the application's, and is untouched). The table dies with its last
holder, which may be a callback. The last application is retired by
`releaseModules()` before the participant is deleted, so a root and a mid both
leave with none.

**C0-018, the two exit-time slots (COL0-F2b).**

- `pf_Utilize` (`pf_App`): owned by the flow as a `std::shared_ptr` (a scope local in
  `pf_Submit_Flow::run()`, main's in the legacy `App.cpp` path), and reached by
  `pf_AppService_Commands_Listener` through `pf_Shared<pf_Utilize> m_Utilize`, which
  the listener loads once per sample. THE ORDER: the teardown
  (`departOrderly()` on the normal path, `deleteParticipant()` on the error paths)
  deletes the reader, and OpenDDS releases its last reference to the listener,
  which dies and takes the slot's reference with it (measured under ASan:
  `DataReaderImpl::cleanup()` -> `~pf_AppService_Commands_Listener`); then the
  scope's `shared_ptr` frees the object. A store of null after the teardown would
  write into the freed listener -- measured, and not landed.
- `pf_Utilize_ReducedCosts` (`pf_SubService`, and a mid's upward face): owned as a
  `std::shared_ptr` by the service (the subproblem main; the mid's manager), and
  reached by `pf_ReducedCosts_Listener` through the courier's
  `pf_Shared<pf_Utilize_ReducedCosts>` slot, which the listener loads once per
  callback. THE ORDER, at the subproblem service's exit and on each of its error
  paths once DDS is up: `deleteParticipant()` (the reader goes, no callback is in
  flight), `TheServiceParticipant->shutdown()`, null into the courier's slot,
  main's reference dropped -- the object is freed -- then `exit(0)` or the return.

## 4. The faces done by COL0-F2b (row 9b2)

The two faces s3's first version left open -- **C0-019 (ii)** (the reply table)
and **C0-018** (`pf_Utilize_ReducedCosts` and `pf_Utilize`) -- were done by
COL0-F2b and are recorded in s3 above; both ledger items are CLOSED. What the
rule still does not touch is the DDS-entity and listener-object teardown itself
(C0-009, AF-005, AF-006, AF-015), which is COL0-F2c's.

## 5. The knob

`hold_callback_ms:<n>` (docs/design/chaos_mode.md): a DDS callback that loaded a
slot sleeps n ms right after its one `load()`, before it uses the copy. Its one
site this pass is the RMP's child-status hook; the lane
`pf_e2e_pf003m_pause_before_submit_chaos` holds the root's hook 1500 ms on the
pause acknowledgment the root reads just before campaign 2's module retires
campaign 1's.

What the knob does and does not show, measured (SEAM-1b): the RMP receives every
DDS sample on one transport thread, so while a callback is held the next module
cannot arrive and the retire it triggers follows the callback (V9: the hold ended
at .973, the retire at .977); and in W1 the harness's teardown waits for the
pause acknowledgment that the held thread delivers. The knob therefore did not
turn X2 into a use-after-free under ASan at HEAD; X2's RED is TSan's
missing-happens-before report on W1 (3 of 3 runs at HEAD, 0 of 3 after), which
the slot removes by construction.
