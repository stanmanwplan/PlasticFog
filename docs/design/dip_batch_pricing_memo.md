# DIP batch pricing hook -- design memo

Confirmation-grade memo written before any vendor source was modified. Every
claim below carries a file:line citation into the vendored DIP 0.95.1 sources
at `~/dev/vendor/coin-or/Dip/Dip/src`, read at the pristine revision whose
hashes are recorded in Phase A3 of the pass report.

The problem this memo is the design for: DIP calls
`pf_DecompApp::solveRelaxed()` once per block. Each call publishes
`PRICE_VARIABLES` over OpenDDS to one subproblem service and blocks until that
service answers. The calls are made from a loop, so the remote solves are
**serialized** inside every pricing round -- three round trips where one would
do. The fix is a pre-hook that lets an application answer *all* blocks of a
round in one call, so it can publish every block's prices together and let the
remote solves overlap.

---

## M1. Confirmation of the verified facts

### V1 -- the all-blocks gate. CONFIRMED.

`DecompAlgo.cpp:4753-4757`:

```cpp
   int doAllBlocks = false;

   if (m_phase          == PHASE_PRICE1 || m_rrIterSinceAll >= m_param.RoundRobinInterval) {
      doAllBlocks      = true;
      m_rrIterSinceAll = 0;
   }
```

The branch opens at `DecompAlgo.cpp:4767` (`if (doAllBlocks) {`) and closes at
`DecompAlgo.cpp:4928` (`} //END: if(doAllBlocks)`). The round-robin subset
branch is the `else` at `DecompAlgo.cpp:4929`, closing at
`DecompAlgo.cpp:5149` (`}//END: else(doAllBlocks)`). The hook fires only inside
the `doAllBlocks` branch; round-robin rounds keep the per-block path untouched.

### V2 -- the OpenMP pragma and the internal wrapper call. CONFIRMED.

`DecompAlgo.cpp:4814-4816`:

```cpp
#pragma omp parallel for schedule(dynamic, m_param.SubProbParallelChunksize)
      for (int subprobIndex = 0 ; subprobIndex < m_numConvexCon;
	   subprobIndex++) {
```

The pragma carries **no `#ifdef _OPENMP` guard**. Compiled without OpenMP it is
an unknown pragma -- and `-Wno-unknown-pragmas` is in `CXXFLAGS` for this build,
so it is not even a warning -- and the loop runs serially. That is why the
current system behaves.

The `#ifdef _OPENMP` blocks in the region cover only setup and debug output:
`DecompAlgo.cpp:4768-4778` (the `omp_set_num_threads` block, which selects
`min(m_param.NumConcurrentThreadsSubProb, m_numConvexCon)` when
`m_param.SubProbParallel` is set and `1` otherwise),
`DecompAlgo.cpp:4823-4832` (per-thread debug print) and
`DecompAlgo.cpp:4874-4878` (the closing banner).

The loop body's call is DIP's **internal** wrapper, `DecompAlgo::solveRelaxed`,
at `DecompAlgo.cpp:4836-4845`:

```cpp
	 solveRelaxed(redCostX,
		      origObjective,
		      alpha,
		      nCoreCols,
		      false,//isNested
		      subModel,
		      &solveResult,
		      potentialVarsT[subprobIndex],
		      timeLimit);
```

### V3 -- shared arrays, per-block alpha. CONFIRMED.

`redCostX` is allocated once per `generateVars` call at `DecompAlgo.cpp:4700`
and filled once at `DecompAlgo.cpp:4726` by `generateVarsCalcRedCost`.
`origObjective` is a single array for the round. The only per-block quantity in
the loop is the convexity dual, `DecompAlgo.cpp:4819`:

```cpp
	 double             alpha           = u[nBaseCoreRows + subprobIndex];
```

This is what makes a batch hook well-formed: one `redCostX` and one `origCost`
describe the whole round, so a hook taking the two arrays plus a block list
loses no information relative to N separate per-block calls.

### V4 -- the application override is consulted inside the internal wrapper. CONFIRMED.

`DecompAlgo::solveRelaxed` is defined at `DecompAlgo.cpp:6279`. The application
consult is at `DecompAlgo.cpp:6340-6346`, and the fallback to DIP's built-in IP
solve is gated at `DecompAlgo.cpp:6372`. Quoted in full under M2.

### V5 -- the collection pass and the nested loop. CONFIRMED.

After the pricing loop, `DecompAlgo.cpp:4850-4872` walks `potentialVarsT[b]`
recomputing the per-block `alpha` for `DecompVar_Point` variables (a debug-print
pass); `DecompAlgo.cpp:4880-4886` merges every block's list into
`potentialVars`; `DecompAlgo.cpp:4888` frees the array. The **serial** nested
loop over `m_modelRelaxNest` follows at `DecompAlgo.cpp:4894-4917`, calling the
internal wrapper with `isNested = true` at `DecompAlgo.cpp:4903`.

**Out of scope, not touched.** Relevant later to nested decomposition, not now.

### V7 -- `DecompMain.cpp` concurrency is unrelated. CONFIRMED.

`m_param.Concurrent` (`DecompParam.h:283`) and `m_param.ConcurrentThreadsNum`
(`DecompParam.h:302`) are consumed only in the standalone driver
`DecompMain.cpp` -- at lines 86, 112, 123-124, 152-153, 333, 337 and 407 -- where
they fork whole alternative *solves* of the same MILP and race them. Nothing in
that machinery touches subproblem pricing. Ignored.

---

## M2. The consumption seam

`DecompAlgo.cpp:6334-6366`, verbatim:

```cpp
   DecompSolverStatus solverStatus = DecompSolStatNoSolution;
   DecompVarList userVars;

   //#ifndef RELAXED_THREADED
   if (m_param.SolveRelaxAsIp != 1) {

      if (isNested) {
         solverStatus
            = m_app->solveRelaxedNest(whichBlock, redCostX, alpha, userVars);
      } else {
         solverStatus
            = m_app->solveRelaxed(whichBlock, redCostX, alpha, userVars);
      }

      DecompVarList::iterator it;

      for (it = userVars.begin(); it != userVars.end(); it++) {
         if ((*it)->getBlockId() == whichBlock) {
            if ((*it)->getVarType() == DecompVar_Point) {
               (*it)->setReducedCost((*it)->getReducedCost() - alpha);
            }
         }
      }

      if (!m_param.SubProbParallel) {
         m_stats.thisSolveRelaxApp.push_back(m_stats.timerOther2.getRealTime());
      }

      nNewVars        = static_cast<int>(userVars.size()) - nVars;

   }

   m_isColGenExact = (solverStatus == DecompSolStatOptimal);
```

and the fallback gate immediately after, `DecompAlgo.cpp:6372`:

```cpp
   if ((!m_isColGenExact && nNewVars <= 0) || (m_param.SolveRelaxAsIp == 2)) {
```

with the `else` at `DecompAlgo.cpp:6557-6561` that takes the application's
answer as the result:

```cpp
   }else{
      // We didn't solve the subproblem as a generic MIP, so just take user
      // variables.
      vars = userVars;
   }
```

**Status handling, stated plainly.** Exactly two things are derived from the
application's return:

1. `m_isColGenExact = (solverStatus == DecompSolStatOptimal)`. Only
   `DecompSolStatOptimal` counts as exact; every other status, including
   `DecompSolStatFeasible`, leaves `m_isColGenExact` false.
2. `nNewVars = userVars.size() - nVars`, where `nVars` was `vars.size()` at
   entry (`DecompAlgo.cpp:6321`). In the pricing loop `vars` is
   `potentialVarsT[subprobIndex]`, freshly allocated and empty, so `nVars` is 0
   and `nNewVars` is simply the number of columns the application returned.

The two combine at `:6372`: DIP runs its built-in IP solve unless the
application was exact **or** returned at least one column. So an application
that returns nothing, for any reason, is transparently backed by DIP's own CBC
pricing for that block. That is the property the degraded path depends on, and
splicing at this seam preserves it exactly.

This is the insertion point for hook-provided variables (the splice lands at
`DecompAlgo.cpp:6338-6346`): assigning `userVars`
and `solverStatus` here, in place of the direct `m_app->solveRelaxed` call,
leaves the alpha adjustment, `nNewVars`, `m_isColGenExact`, the fallback gate
and `vars = userVars` all running on unchanged code.

---

## M3. Every other call site of the internal `solveRelaxed`

| # | Site | Context | Hook applies? |
|---|---|---|---|
| 1 | `DecompAlgo.cpp:3486` | `DecompAlgo::generateInitVars` (`:3399`), non-nested loop over `m_modelRelax` | No |
| 2 | `DecompAlgo.cpp:3515` | `generateInitVars`, nested loop over `m_modelRelaxNest`, `isNested=true` | No |
| 3 | `DecompAlgo.cpp:4836` | **the `doAllBlocks` pricing loop** | **Yes -- the only hooked site** |
| 4 | `DecompAlgo.cpp:4903` | nested models inside the `doAllBlocks` branch, `isNested=true` (V5) | No |
| 5 | `DecompAlgo.cpp:4986` | round-robin `else` branch, single block from `solveRelaxedWhich` | No |
| 6 | `DecompAlgo.cpp:5035` | round-robin `else`, per-block user duals (`redCostXb`, `uBlockAdj`) | No |
| 7 | `DecompAlgo.cpp:5100` | round-robin `else`, default block selection | No |
| 8 | `DecompAlgo.cpp:5131` | round-robin `else`, nested models, `isNested=true` | No |
| 9 | `DecompAlgoRC.cpp:348` | inside `#if 0` -- dead code | No |

Sites 1 and 2 are initial-variable generation. There is no heuristic call site:
`m_app->solveRelaxed` is consulted from exactly one place in the whole library,
`DecompAlgo.cpp:6345`.

**Phase I.** `PHASE_PRICE1` forces `doAllBlocks` unconditionally (V1), so the
hook **will** fire during Phase I. This is correct and needs no special case:
in Phase I the arrays passed to the hook are the Phase-I reduced costs and
original costs -- computed by the same `generateVarsCalcRedCost` at
`DecompAlgo.cpp:4726` -- and the application-side path is identical. The
application cannot and need not distinguish the phase.

---

## M4. The insertion design

### (a) `DecompApp.h` -- the new virtual

Added beside the existing `solveRelaxed` / `solveRelaxedNest` declarations
(`DecompApp.h:344-357`), in the same style and with the same
default-unimplemented shape:

```cpp
   virtual DecompSolverStatus solveRelaxedAll(
      const double*                                  redCostX,
      const double*                                  origCost,
      const std::vector<int>&                        blocks,
      std::map<int, DecompVarList>&                  varsPerBlock,
      std::set<int>&                                 blocksAnswered) {
      return DecompSolStatNoSolution;
   }
```

Type choices, each justified against a concrete need:

- **`DecompVarList` rather than `std::list<DecompVar*>`.** They are the same
  type -- `Decomp.h:97` reads `typedef std::list<DecompVar*> DecompVarList;` --
  and every other virtual in this header spells it `DecompVarList`. Using the
  typedef is the style-matching choice and adds no include.
- **`redCostX` and `origCost` as bare pointers.** Matches the existing
  `solveRelaxed(whichBlock, redCostX, alpha, varList)` signature and V3: these
  are the round's two shared arrays, indexed over `nCoreCols` core columns.
- **`blocks` as `const std::vector<int>&`.** The caller knows which blocks this
  round covers. Passing the list rather than a count keeps the hook honest if a
  future caller ever hooks a subset, and matches `solveRelaxedWhich`, which
  already speaks in `std::vector<int>` of block ids (`DecompApp.h:339`).
- **No `alpha`.** Deliberate. `alpha` is per block, `u[nBaseCoreRows + b]`, and
  DIP already subtracts it from every returned `DecompVar_Point`'s reduced cost
  at the consumption seam (M2). Passing alphas in would invite an application
  to subtract them itself and be charged twice. The hook returns raw reduced
  costs exactly as `solveRelaxed` does, and DIP does the alpha arithmetic. This
  is the single most important compatibility property of the signature.
- **`varsPerBlock` keyed by block id.** The natural output shape, and it lets
  the splice at (c) find a block's columns in one lookup.
- **`blocksAnswered` separate from `varsPerBlock`.** A block can be answered
  *with zero columns* -- a legitimate "I solved it, there is nothing attractive
  here" -- and that is a different statement from "I did not answer". Keying
  only off `varsPerBlock` would conflate them and rob the application of the
  ability to say the former. `std::set<int>` because membership lookup is what
  the splice does, once per block.
- **Return `DecompSolverStatus`.** The status applies to the batch as a whole
  and is what the splice hands to each answered block, so those blocks reach
  `m_isColGenExact` on exactly the same rule as the per-block path. Default
  `DecompSolStatNoSolution` (`Decomp.h:218`), the same default the existing
  `solveRelaxed` returns.

**Default semantics.** An application that does not override this gets
`DecompSolStatNoSolution` with both output containers left untouched, so
`blocksAnswered` is empty, so the splice at (c) never fires for any block, so
every block takes the pre-existing `m_app->solveRelaxed` path. Unmodified
applications are byte-for-byte unaffected.

### (b) The call, at the top of the `doAllBlocks` branch

Placed immediately after `if (doAllBlocks) {` at `DecompAlgo.cpp:4767` and
**before** the `#ifdef _OPENMP` thread setup, so it is unambiguously outside
any parallel region:

```cpp
      std::vector<int> batchBlocks;
      for (int b = 0; b < m_numConvexCon; b++) {
         batchBlocks.push_back(b);
      }
      m_batchVars.clear();
      m_batchAnswered.clear();
      m_batchStatus = m_app->solveRelaxedAll(redCostX, origObjective,
                                             batchBlocks,
                                             m_batchVars, m_batchAnswered);
```

with `m_batchVars`, `m_batchAnswered` and `m_batchStatus` as `DecompAlgo`
members, cleared again after the collection pass (V5) so nothing leaks into the
round-robin branch or the next round.

**Thread safety is by construction, not by lock.** The three members are
written once here, on the single thread that entered `generateVars`, before the
`#pragma omp parallel for` at `:4814` exists. During the parallel region they
are read-only: the splice at (c) does a `find` on `m_batchAnswered` and a
`find` on `m_batchVars`, and both are `const`-qualified operations on
containers nobody is mutating. They are cleared after the region has joined.
The patch says this in a comment at the clear site.

### (c) The splice, inside the consumption seam

At `DecompAlgo.cpp:6338`, at the head of the existing
`if (m_param.SolveRelaxAsIp != 1) {`:

```cpp
   if (!isNested && m_batchAnswered.count(whichBlock)) {
      // this block was answered by the batch pre-hook
      userVars    = m_batchVars[whichBlock];
      solverStatus = m_batchStatus;
   } else if (m_param.SolveRelaxAsIp != 1) {
      ... existing body, unchanged ...
   }
```

except that the alpha-adjustment loop, the stats push and the `nNewVars`
computation must run for the spliced case too, so in the actual patch the
splice replaces only the two-line `m_app->solveRelaxed` call and leaves the
rest of the block's body shared. `isNested` is checked because nested models
are out of scope (V5) and must never consume a batch answer.

Everything downstream runs unchanged: the `- alpha` adjustment for
`DecompVar_Point`, `nNewVars`, `m_isColGenExact`, the `:6372` fallback gate,
`vars = userVars`, the sparse-model sanity check, the `potentialVarsT`
collection at `:4880`. This is what keeps the acceptance math byte-identical
and keeps DIP's per-block CBC fallback intact for every block the application
did **not** answer.

---

## M5. `RoundRobinInterval` -- default and implication

`DecompParam.h:640`, inside the defaults initializer:

```cpp
      RoundRobinInterval   = 0;
```

declared at `DecompParam.h:133` and read from the parameter file at
`DecompParam.h:388`.

**The default is 0, and the gate is `>=`.** So
`m_rrIterSinceAll >= m_param.RoundRobinInterval` is `>= 0`, which is true for
every non-negative value of a counter that starts at 0 (`DecompAlgo.h:1016`)
and is only ever incremented (`DecompAlgo.cpp:5064`) or zeroed. On the default
configuration the condition is **unconditionally true**.

Implications, both of which matter to this pass:

1. **The hook fires on every pricing round**, in `PHASE_PRICE2` exactly as in
   `PHASE_PRICE1`. The `PHASE_PRICE1` disjunct in the V1 test is redundant at
   default settings. There is no "sometimes batched, sometimes not" regime to
   reason about on the demo problems, and the overlap assertion in Phase C can
   therefore expect batching in every round rather than in a distinguished
   subset.
2. **The round-robin `else` branch at `DecompAlgo.cpp:4929-5149` is dead code
   at default settings** -- it needs `RoundRobinInterval >= 1` to be reachable
   at all. PlasticFog does not set it: the observed pf002 solve prices all
   three blocks in each of its 7 rounds, 21 requests, which is the all-blocks
   branch every time. So the "round-robin rounds keep the per-block path
   untouched" guarantee of V1 is, on this configuration, a guarantee about a
   path that never executes. It remains worth honoring for upstream
   correctness and for any user who does set the parameter.

---

## Stop-rule disposition

The memo stop-rule asked for an AMBER stop on any structural surprise making
M4(c) unimplementable without touching the acceptance math. None was found. The
seam at `DecompAlgo.cpp:6334-6346` assigns `solverStatus` and fills `userVars`
and does nothing else; both are ordinary locals; every consumer of them is
downstream. Splicing values in is a strictly smaller change than the
alternative of adding a second code path.

One structural note that is not a surprise but is worth recording: `nNewVars`
is computed as `userVars.size() - nVars` where `nVars` is the size of a
*different* list (`vars`, i.e. `potentialVarsT[b]`). In the pricing loop that
list is always empty so the expression is correct by accident rather than by
construction. It is DIP's existing arithmetic, it is inside the untouchable
acceptance math, and the patch neither depends on it nor changes it.

---

## Decision record: Option P, considered and rejected

**Option P** -- do not patch DIP at all. Build DIP with `-fopenmp` and set
`m_param.SubProbParallel = true` with `NumConcurrentThreadsSubProb >= 3`. The
`#pragma omp parallel for` at `DecompAlgo.cpp:4814` then runs the per-block
`solveRelaxed` calls on separate threads, each blocking on its own DDS reply,
and the remote solves overlap. Zero vendor source changes.

It is genuinely viable, and it was rejected for six reasons:

1. **It cannot batch.** Each block still publishes its own request whenever its
   thread happens to reach it. There is no single point in the code where "all
   of this round's prices go out together", so there is no shared round
   context, no single arming step, and no way to give the subproblem services a
   coherent view of the round. Overlap becomes an emergent property of the
   thread scheduler rather than something the application asked for -- which
   also means it cannot be *asserted*, only observed.
2. **It makes `pf_DecompApp::solveRelaxed` re-entrant from N threads DIP
   chooses.** The reply table, the DDS listener callbacks, the solver state
   machine and the degradation bookkeeping would all have to be safe under a
   thread count set by a vendor parameter. The hook, by contrast, keeps every
   PlasticFog line on the single DIP-calling thread.
3. **Upstream already treats parallel mode as a degraded-instrumentation
   path.** `DecompAlgo.cpp:6358` and `:6604` guard the per-solve stats with
   `if (!m_param.SubProbParallel)`, so turning it on silently drops
   `thisSolveRelaxApp` and `thisSolveRelax` timing -- exactly the numbers this
   work needs in order to demonstrate an improvement.
4. **It parallelizes the wrong thing.** The pragma covers the whole internal
   `solveRelaxed`, including DIP's built-in CBC fallback, which is CPU-bound
   local work. Our bottleneck is network latency. Option P oversubscribes cores
   to hide a wait.
5. **It is a build-configuration dependency for a correctness-visible
   behavior.** Every deployment would need an OpenMP-enabled DIP; a build
   without it silently reverts to serialized pricing with no diagnostic.
6. **It has no upstream value.** It is a configuration choice users already
   have. The hook adds a *capability* -- batch pricing -- that any distributed
   `DecompApp` can use, single-threaded, on a stock build.

The hook and Option P are not mutually exclusive: an application using the hook
still works correctly under `SubProbParallel`, because the batch results are
written before the parallel region and only read inside it (M4(b)).

---

## M6. The local pass (LR step 3)

*Added by LR step 3. It changes nothing about the hook or its DIP-side
contract; it records what the APPLICATION does inside one call to
`solveRelaxedAll()` when the document designates a block `placement.local`.*

### What a local block is, in one line

A child whose binding says `placement.local` has **no subproblem service**. Its
compile unit travels to the parent's `RMP_MODULE` as `pf.local.<id>.*`
attributes (LR step 2), `setupRmp()` compiles it beside the master's own model,
and this hook prices it in process.

### Where the pass sits, and why exactly there

`solveRelaxedAll()` is arm-all, publish-all, collect-all. The local pass is a
fourth phase spliced between the third and the fourth:

| phase | what |
|---|---|
| publish loop | per block: `buildReducedCostsForBlock()`, then either arm+publish (remote) or **defer** (local) |
| `raiseReducedCostsPublished(...)` | true when ANYTHING was dispatched -- a remote publish or a local deferral |
| **the local pass** | **per deferred block: solve in process, `buildVarForBlock()`** |
| collect loop | per published block: `waitForBlock()`, `buildVarForBlock()` |
| terminal | one transition, now conditioned on the local blocks as well |

**After the last publish** is the load-bearing half. Every remote request is
already on the wire when the local pass begins, so the remote nodes compute
while this thread computes and the local work is hidden under the collect
window rather than added to the round. A local solve interleaved *inside* the
publish loop would have delayed every later publish and shrunk the very overlap
it was meant to create -- which is the whole reason the deferral exists.

**Before the first wait** is the other half: the pass must finish before this
thread blocks, or it is not overlapping anything.

### No new thread

The pass runs on the DIP-calling thread, inside the hook -- the same thread
that is about to spin in `pf_ReplyTable::waitForBlock()`. The only other thread
in the exchange stays the OpenDDS listener filling remote slots through the
reply table's own locking (M2). The engines are per-call instances on this
thread; this process already runs Cbc on it as a Benders master, and DIP's own
per-block fallback runs CBC on it too. Pause/resume is unaffected:
`awaitResumeAtRoundBoundary()` runs before the round, and a `cmd_HALT` arriving
during a local solve is honored at the next round boundary exactly as during a
remote wait.

Measured on `tests/fixtures/lr/local_leaf` (mixed: block 1 local, block 0
remote), from `solver.pricing_diag` `monotonic_us`, one thread id for every
record in the round:

```
round 1  publish block 0 sent          31507773906
         publish block 1 local_deferred 31507774233
         local   block 1 begin          31507774272   <- after the remote request
         local   block 1 solved         31507776020
         reply   block 0 filled         31507777106   <- after the local answer
```

### What DIP sees

Nothing new. The column enters through the SAME `buildVarForBlock()` a remote
reply enters through -- called, not copied -- so a local block is
indistinguishable from a remote one downstream, `empty_reply` included. The
round still raises `ev_reduced_costs_published_ok` once and exactly one terminal
event, and the frozen transition CSV gains no state and no event.

### Structurally absent from every existing document

`m_LocalBlocks` is empty unless the document designates a local block. On every
other document the local arm of the publish loop is one lookup in an empty set
per block, the local pass iterates an empty vector, and the terminal
conjunction gains `0 == 0`.

### When a local block cannot be priced (LR step 4)

A local block's failure is NOT a new kind of failure, and the local pass's
failure arm exists to make that a compiled fact. On a failed
`solveLocalBlock()` the arm records the degradation and then hands the block to
`recordNoSolution()` -- the same function the collect loop's `reply_lost` arm
below it calls for a REMOTE block that answered unusably. Ruling P1's one
resolver, `actionApplyMissingSubproblemPolicy()`, then governs it under the
block's own `PF_SUBPROB_POLICY_<id>`: substitute, abort or retry, with the mid
and resource rules applying unchanged. No policy value, no cause value, no
state and no CSV row was added.

The outcome is built by `pf_LocalBlock_FailureOutcome()` in the DDS-free
`pf_LocalPricing` unit rather than here, so the claim below is proved by
`pf_LocalPricing_Tests` and not only by a lane.

**The cause is `ReportedFailure`, and the other three are structurally
unreachable.** `pf_FailurePolicy.h` defines that cause as "the peer answered,
but the answer is unusable", which is exactly what happened: the model was
asked, it ran, and what came back cannot be priced.

| cause | why a local block cannot produce it |
|---|---|
| `ReplyTimeout` | Nothing waits. A local block never reaches `m_ReplyTable.arm()` and never joins `publishedBlocks` -- the publish loop's local arm `continue`s before both -- so the collect loop, the only site that raises this cause on the price path, never iterates it. There is no slot, no watermark, and therefore no stale-reply or deferral path either. |
| `WriteFailure` | Nothing is written. The request never leaves this process. |
| `Paused` / `Stopped` | There is no child process to pause or stop. A `cmd_HALT` reaching this master is still honored at the round boundary. |

One consequence worth stating out loud: `retryAppliesTo(ReportedFailure)` is
false, so a local block configured `retry` falls through to its `then` policy
with the existing WARNING said out loud -- the same treatment a remote reported
failure gets, for the same reason.

The one record a substituted local block DOES carry with a `ReplyTimeout` cause
is memo B5's round-skip (`detail=round_skipped_after_substitution`), written by
the publish loop's substitution arm for EVERY substituted block, local or
remote, with `waitedMilliseconds = -1`. That is bookkeeping about a skip, not a
wait, and it is shared rather than local.

An empty local column is not routed here at all: it is `empty_reply` through
`buildVarForBlock()`, which is where an empty REMOTE reply is handled.

### Provenance (LR step 4)

A successful local price also records one `pf_ResultsLocalBlock` per block --
`{ blockId, subproblemServiceId, engine, rounds }` -- drained by the solver
manager into `provenance.localBlocks` on the envelope, and onto a mid's own
`perNode` entry so a mid reports its own. It is written ONLY when non-empty, so
a document that designates no local block serializes the bytes it always did.

`provenance.pricing` is untouched by locality: a local block was priced by the
model that owns it, which is what `distributed` claims. The record is made where
the fact is true -- after a column exists -- so a block that was designated
local and never produced one is reported as a degradation, not as local
provenance.
