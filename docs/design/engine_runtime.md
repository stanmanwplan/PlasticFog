# Engine runtime: per-binding dispatch

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

E-track pass 2. E0 built the seam, E1 built and proved the HiGHS backend and
left it refused at submit; this pass makes the binding's `solver.engine`
actually decide which engine solves, and retires the refusal it earned.

**Read section 6 before reading anything else as a claim about running
behavior.** Nothing here should be read as a statement about a live
constellation unless it names the lane that proves it.

Companion memos: [`engine_seam.md`](engine_seam.md) (the interface and the
inventory it came from), [`engine_highs.md`](engine_highs.md) (the pin, the
math gate, the transport), [`benders_binding.md`](benders_binding.md) (the
resource-directed loop).

---

## 1. THE DISPATCH TABLE

Four roles, and only three of them dispatch.

| Role | Default engine | Dispatches on `solver.engine`? | Site | Engines legal at this role |
|---|---|---|---|---|
| `priceSubproblem` | `symphony` | **yes** | `pf_SubprobService_Solver_Manager::runSymphony()` | symphony, clp, cbc, **highs** |
| `resourceSubproblem` | `clp` | **yes** | `pf_SubprobService_Solver_Manager::onAllocationEvent()` | clp, cbc, **highs** |
| `resourceMaster` | `cbc` | **yes** | `pf_BendersMaster::solveMaster()` | cbc, clp, **highs** |
| `priceMaster` | `dip` | **NO** | -- | dip only |

### 1.1 Why `priceMaster` does not dispatch, and must not

`AlpsDecompModel::solve()` is a **coordinator**, not an engine. It runs a
branch-and-price search that repeatedly asks `pf_DecompApp` for columns and
selects its own IP solver internally through `DecompIPSolver`. It does not
answer "solve this matrix", it answers "run this decomposition"
([`engine_seam.md`](engine_seam.md) is where that reasoning was first written
down, and it is why `dip` is not in the backend registry at all).

So there is no seam site at a price master to dispatch at. An engine named
there would be **accepted and then silently ignored** while DIP ran the
campaign -- which is why E2's role table refuses it rather than leaving it
merely inert. See section 5.

### 1.2 How the name reaches the runtime

```
document  solver.engine
   |
   v  pf_ProblemGraph_Builder::stampSolver()
module attribute  pf.solver.engine
   |
   v  pf_OpService_OverallProblem_Listener  (copies the child's attributes wholesale)
   |
   +--> pf_RmpService_Solver_Manager      -> m_BendersConfig.engine  (resourceMaster)
   +--> pf_SubprobService_Solver_Manager  -> pf_SolverEngineNameFor_SubService()
                                              (priceSubproblem, resourceSubproblem)
```

**An absent attribute resolves the ROLE DEFAULT, never a fixed name.** A legacy
`.zpl` submission never builds a `pf.problem_definition.v1` document at all, so
no attribute exists to read; the price child must then resolve `symphony` and
the resource child `clp`, which is exactly what those sites did before dispatch
existed. Passing the caller's own default in makes that identity structural
rather than a coincidence of one default matching one site -- and it is what
keeps every inherited lane byte-stable.

**An UNKNOWN name is never corrected.** It is returned as written and the
registry refuses it at the call site. A silent fallback to a different engine
than the document named is precisely the substitution the seam exists to make
impossible.

---

## 2. THE CONTAINER STAYS PUT

The single most important rule in this memo, and the one most easily lost.

**The engine selection decides who SOLVES. It never decides what HOLDS the
model.**

| Site | Container | Owned because |
|---|---|---|
| Benders master | `OsiClpSolverInterface` | `OsiCbcSolverInterface` caches a `CbcModel` at its first solve and rows added afterwards never reach that cache -- with two feasibility cuts installed it reported a manifestly feasible master INFEASIBLE. Measured, not inferred ([`benders_binding.md`](benders_binding.md) s5). A Benders master grows by rows every round, so this is the main path, not a corner case. |
| Resource child | `OsiClpSolverInterface` | The allocation is applied by EQUAL BOUNDS so the column set never changes between rounds, which is what keeps a basis meaningful. Required, not preferred. |
| Price child | `OsiSymSolverInterface` | A value member loaded from argv once per campaign -- its SYMPHONY environment reset at the campaign's setup since eng1 -- and re-stamped with each round's objective coefficients, its granularity restored before every solve (s2.2). |

A selected engine that is not the container's kind performs its solve by
**READING the container**. `pf_Engine_Highs` builds a `HighsLp` from the
caller's model, solves the HiGHS copy, and leaves the caller's model untouched.

### 2.1 THE GENERALIZED FRESH-INSTANCE RULE

E0 wrote the integral master site as `create("cbc")` and a fresh `CbcModel` per
round, because cbc holds no model and the fresh tree was therefore unavoidable
rather than remembered.

E2 **generalizes that rule rather than relaxing it**:

> Whatever engine the binding names, a FRESH INSTANCE is constructed at the
> dispatch site on every solve and discarded at the end of it. Nothing survives
> a round boundary.

That is now a rule every engine obeys, instead of a consequence of one
wrapper's shape. Stated at the site in `pf_BendersMaster::solveMaster()`.

**Warm start is caps-dependent, and correctness wins.** `highs` has none --
`caps().warmStartPrimal` and `warmStartDual` are both `false` and say so in
advance rather than letting a caller discover it. The recourse LP is therefore
re-solved cold each round under highs. Oracle equality is the gate, and
`pfe004h` reaching 40.0 is what pays for it.

**What the rule covers, measured (eng1, 19.B19).** The rule is about ENGINES,
and it holds for them: every `pf_SolverEngineBackend` is created per solve and
discarded. It is NOT true of the price child's CONTAINER, which s2 keeps on
purpose: `m_OsiSymph` is one SYMPHONY environment that lives across rounds, and
until eng1 across campaigns too (a new campaign re-loaded the model into the
same environment). "Nothing survives a round boundary" was false of it in one
way that mattered -- SYMPHONY's objective granularity (s2.2). Since eng1 the
environment is reset at every campaign's setup and the granularity restored
before every solve, which makes the rule true for what a solve can see.

**What the rule does not cover: the root's oracle.** The fused LP a placed
root solves is not a dispatch through the seam (`pf_OracleEngine.cpp` calls
HiGHS, and cuOpt's raw solve, itself), and the root keeps what the next
revision's solve starts from where the revision changed only that LP's data:
CLP's solver with its basis, HiGHS's object, and the point of its last answer
for PDLP (`pf.oracle.root_warm`; `oracle_and_engines.md`, section 4). Every
engine behind the seam is still a fresh instance per solve.

### 2.2 THE PRICE CHILD'S SYMPHONY ENVIRONMENT (eng1, XX-033)

SYMPHONY files a `granularity` parameter -- the gcd of the integer objective
coefficients, minus 1e-7 -- the first time it solves a non-zero objective, and
recomputes it only while the parameter is still at its default 1e-7
(`Master/master.c:1055-1077`); its search then fathoms every node within
`granularity` of the incumbent. On one environment re-stamped every round, an
integer first round left its gcd in force for every later round, and a round
with fractional reduced costs could return a column up to that gcd worse than
its optimum as proven optimal. Measured by `tests/tools/sym_granularity/` on the
leaf's own seam and call order: round 2 returned 35.00 against an optimum of
33.54 under a granularity of 3 filed by round 1.

Two rules, at the environment's owner (`pf_SubprobService_Solver_Manager`):

* **Per round**: `runSymphony()` restores the default
  (`setSymParam("granularity", 1e-7)`) after the re-stamp and before the
  solve, so SYMPHONY recomputes it from THIS round's objective exactly as a
  fresh environment would. One parameter write, about 0.4 us; a `reset()` and
  a reload of the MPS cost 10-60 us, and the parameter is the only state a
  round inherited that changed an answer.
* **Per campaign**: `setupSubprob()` replaces `m_OsiSymph` with a fresh
  interface (`m_OsiSymph = OsiSymSolverInterface()`) beside the flag that
  re-loads the model, as the certifier's fresh-container path (engine roles
  memo s5.4) does, so no parameter, no installed incumbent bound and no array
  the old interface cached survives a campaign. `reset()` would re-open the
  environment but keep the interface's cached arrays (objective, bounds,
  matrix, solution) at the old model's size, and a campaign whose model has
  more columns would be read and written through them; the lane
  `pf_e2e_two_problems_child_grows` serves such a campaign. Setup and solve
  run on the one event-loop thread.

### 2.3 WHERE A HIGHS OR CBC STATUS BECOMES A PROOF (eng1)

* **HiGHS proves only at zero gap (XX-034's mechanism).** HiGHS declares
  `kOptimal` once its incumbent is within `mip_rel_gap` (1e-4) or
  `mip_abs_gap` (1e-6) of its dual bound, and every caller of
  `pf_Engine_Highs::solveMip()` reads that status as a proof. Both gaps are 0
  at that one MIP solve site, so `kOptimal` there means the incumbent IS the
  minimizer. Measured on `tests/fixtures/bh2/gap-highs-dw` (two integer points 5
  apart at -1e5): the worse point before, the optimum after. The cost was
  measured over every HiGHS lane and ladder row and is within run-to-run noise
  (ladder total 284 s -> 290 s). Whether an AUTHORED gap may stand as a proof is
  policy, BND-D's.
* **HiGHS's "unbounded or infeasible" is probed (env1 Q1).** On
  `kUnboundedOrInfeasible` -- and on nothing else -- the MIP verb solves the LP
  relaxation (presolve off): infeasible -> `PrimalInfeasible`; unbounded -> the
  MIP with a zero objective: feasible -> `DualInfeasible` (an unbounded
  relaxation with a feasible MIP is an unbounded MIP for rational data),
  infeasible -> `PrimalInfeasible`. Anything else stays `Unknown` with one
  `solver.unbounded_probe` record. A price leaf's `DualInfeasible` is env1's
  named terminal (`solver.block_unbounded`); an integral resource master's is
  the `unbounded` verdict the LP master already reported.
* **Cbc asks unbounded before infeasible, and infeasible is a proof only when
  Cbc proved it (B91).** `pf_CbcExitToOutcome()` asks
  `isProvenDualInfeasible()` (secondary status 7) first; `isProvenInfeasible()`
  is a proof at secondary status 1 (the root relaxation proved infeasible). At
  secondary 0 -- the search finished and found nothing -- it is a proof only over
  a bounded relaxation, and Cbc answers it for an UNBOUNDED one too (measured on
  unb-dw's block: status 0, secondary 0, no incumbent). So that one outcome is
  left to `solveFreshTree()`, which probes copies of the model as the HiGHS verb
  does (Clp relaxation; zero-objective tree) and answers `PrimalInfeasible`,
  `DualInfeasible` or `Unknown` with the same record.

---

## 3. F2 -- THE CONSUMPTION BRANCH

After a solve, where do the answers come from?

```
    the engine FILLED the transport      -> take the values from the RESULT
    the engine solves the CALLER'S model -> read them off the model (Osi helpers)
    neither                              -> report that nothing was observed
```

The third arm is **not pedantry**, and it is why the seam grew one method.

`pf_SolverEngineBackend::solvesCallerModel()` -- true for clp, cbc and symphony;
false for highs alone. Read literally, "from the result when filled, otherwise
read the model" is a trap: a highs solve that proved infeasibility WITHOUT
producing a certificate would send the branch to `pf_FarkasRayFromSolver()` on a
Clp model that was never solved, and the numbers that came back would be
indistinguishable from a real Farkas ray. The transport's flags mean **NOT
OBSERVED** when false, and reading an unsolved model is not a way to observe
anything.

### 3.1 Where the branch is applied

| Value | Site | Under clp | Under highs |
|---|---|---|---|
| Farkas ray | resource child, infeasible branch | `pf_FarkasRayFromSolver()` | `resourceResult.ray` |
| Row duals | resource child, optimal branch | `pf_RowDualsFromSolver()` | `resourceResult.duals` |
| Recourse cost | resource child, cut arithmetic | `getObjValue()` | `resourceResult.objective` |
| Recourse cost | resource child, **theta-bound skip test** | `getObjValue()` | `resourceResult.objective` |
| Column solution | price child, reply packing | `getColSolution()` | written into the container via `setColSolution()` |

**The clp path is byte-unchanged.** clp fills no transport, `solvesCallerModel()`
is true, and both helpers read the model exactly as they always did. That the
two sides produce the SAME numbers is not re-derived: E1's
`pf_EngineHighs_Parity_Tests` proves it against a non-degenerate 3x3 with strict
complementarity asserted. Cited, not repeated.

For the recourse cost the substitution is a provable identity rather than an
agreement: `pf_Engine_Clp::solveLp` assigns `out.objective = model.getObjValue()`
unconditionally (`pf_Engine_Clp.cpp:148`).

### 3.2 The price child writes the answer back into the container

Everything downstream of the price solve reads `m_OsiSymph.getColSolution()`.
Rather than branch every reader, the site writes the transported primal into the
container once:

```cpp
if (!solveEngine->solvesCallerModel())
{
    // length checked first -- a short buffer would leave stale values in the tail
    m_OsiSymph.setColSolution(engineResult.primal.data());
}
```

`OsiSolverInterface::setColSolution()` copies into memory the interface owns and
`getColSolution()` returns it "until changed by another call to setColSolution()
or by a call to any solver routine"
(`OsiSymSolverInterface.hpp:455-463`). So one write leaves the whole downstream
path -- the reply packing, the full-name mapping, every count the lanes assert --
reading exactly what it always read, from exactly where it always read it.

This is the **call site writing to its own model**, which is a different thing
from an engine mutating a caller's model. `pf_Engine_Highs` still never touches
it, and that guarantee is what makes the value trustworthy.

### 3.3 MIP duals are never trusted, from any engine

HiGHS reports `dual_valid = false` on a MIP and `pf_Engine_Highs::solveMip()`
leaves the transport unfilled deliberately. Branch-and-bound multipliers certify
nothing about the value function, so a cut built from them would be INVALID
rather than weak -- and an invalid cut is adopted by the master as a constraint
and the result reported as optimal ([`benders_binding.md`](benders_binding.md)
s7.2). Pricing consumes `objective` and `primal` only.

---

## 4. FAILURE MAPPING -- NO NEW MACHINE ROWS

`tests/fixtures/pf_solver_state_transitions.csv` is FROZEN at 76 data rows and
E2 added none. Engine failures are not a new kind of failure; they are a solver
failure, and the table already routes those.

| What fails | Where | Surfaces as | CSV row | Then |
|---|---|---|---|---|
| Engine construction (unknown/unregistered name) at a price child | `runSymphony()` | `pf_ErrorCodes::LookupFailed`, solve returns false | **48** `st_RUNNING_SOLVER, ev_solver_failure -> emit_solver_failure_and_reset -> st_NONE` | master sees no reply -> row **26** |
| Engine solve refusal at a price child | `runSymphony()` | `SolverFailed` | **48** | row **26** |
| Transported primal of the wrong length | `runSymphony()` | `SolverInvalidResult` | **48** | row **26** |
| The master's resolution of a missing price child | RMP | -- | **26** `st_WAITING_SUBPROB_SOLUTION, ev_subprob_solution_timeout, policy=retry\|ignore\|fail -> apply_missing_subproblem_policy -> policy_dependent` | `pf_ResolveNoSolution()` decides Substitute / Retry / Abort |
| Engine construction at a resource child | `onAllocationEvent()` | `LookupFailed`, no cut produced | **48** (`ev_cut_ready` never fires, so row 74 is not taken) | master sees a silent child -> row **72** |
| Engine solve refusal at a resource child | `onAllocationEvent()` | `SolverFailed` | **48** | row **72** |
| No usable certificate under a non-Osi engine | `onAllocationEvent()` | `SolverFailed`, `answered = false` | **48** | row **72** |
| The master's resolution of a missing resource child | RMP | -- | **72** `st_WAITING_SUBPROB_SOLUTION, ev_resource_response_timeout -> apply_missing_subproblem_policy -> policy_dependent` | **Abort** -- Substitute is invalid for a resource child |
| Engine construction or solve failure at the resource MASTER | `pf_BendersMaster::solveMaster()` | failure `pf_Status` returned | -- | propagates at `pf_BendersMaster.cpp:562` (`if (!solved) return solved;`), the campaign abandons, existing abort semantics take the machine to `st_NONE` |

Row numbers are **file line numbers** in the CSV, the convention its own notes
use (row 19's note cites "row 26", and line 26 is that row).

**Why Abort and not Substitute at a resource child.** There is no surrogate for
a CUT. The master holds no copy of the child's recourse model, so a manufactured
cut would either exclude feasible allocations or bound nothing -- and both would
be reported as **optimal** rather than as degraded.
`pf_PolicyIsValidForResourceChild()` is the single place that rule lives, so the
validator and the runtime assert the same thing. E2 reuses it untouched.

**Nothing here is engine-specific**, and that is the design: an engine failure
converges on `pf_NoSolutionOutcome` carrying its cause as DATA, and the
configured policy decides. That is ruling P1, and E2 adds no branch to it.

---

## 5. THE RETIREMENT, AND ITS ROLE BOUND

E2 retires exactly one inventory entry: `engine highs`. `engine cuopt` and
`kind gpu` remain refused with byte-identical messages, asserted explicitly.

Two functions answer two different questions, and both had to move:

| Question | Function | Before E2 | After E2 |
|---|---|---|---|
| "can this build run it at all?" | `pf_ProblemInput::solverEngineIsExecutable()` | highs absent | **highs present** |
| "can it run it HERE?" | `pf_ProblemInput::solverEngineAllowedForRole()` | highs role-**unconstrained** | **highs per-role**, refused at `priceMaster` |

The second is the half that is easy to miss and expensive to get wrong. Before
E2, `highs` sat in the unconstrained set for the same reason `cuopt` and
`custom` do, and that comment justified itself explicitly: *"the compatibility
ratchet already refuses them at submit."* Flip site 1 ends that clause for
highs. An engine that is **executable AND role-unconstrained** would be accepted
at a price master, carry no note, and then be run by DIP -- an
accepted-but-silently-rerouted engine, which is exactly the lie the inventory
exists to prevent.

So highs left the unconstrained set and answers to the same table symphony and
dip answer to, through the **standing `solver.engine_role_incompatible` code**.
No new code string, no new message. `cuopt` and `custom` stay in that set
byte-untouched and are still guarded by their executability refusals.

The E-side (`pf_SolverEngineRegistry::isExecutable`) and the codec side agree at
`true`, and `pf_EngineHighs_Parity_Tests` asserts the two answers **equal** so
they cannot drift apart again.

---

## 6. THE GUARANTEE TABLE -- what this build actually does

| Capability | Status | Proven by |
|---|---|---|
| `solver.engine` honored at a **price subproblem** | **EXECUTES** | `pfe001` -- oracle 6.0, both children on highs, zero symphony solves |
| `solver.engine` honored at a **resource subproblem** | **EXECUTES** | `pfe004h` -- oracle 40.0, both robots on highs, zero clp solves |
| `solver.engine` honored at a **resource master** | **EXECUTES** | `pfe004h` -- integral master on highs, zero cbc solves |
| Dispatch is **per binding**, not per process | **EXECUTES** | `pfe-mixed` -- one campaign, sub1 symphony=2/highs=0, sub2 symphony=0/highs=2 |
| An absent binding resolves the **role default** | **EXECUTES** | `pfe-mixed` control run; and the whole inherited matrix, byte-stable |
| Benders **feasibility** cuts from a TRANSPORTED ray | **EXECUTES** | `pfe004h` -- 2 feasibility cuts installed |
| Benders **optimality** cuts from TRANSPORTED duals | **EXECUTES** | `pfe004h` -- 1 aggregate optimality cut, gap closed to 0.0 |
| HiGHS reaches the SAME optimum as Clp/Cbc | **EXECUTES** | `pfe004h` against pf004b's own oracle, read from `assert_resource.sh` |
| `priceMaster` refuses a non-dip engine | **REFUSED**, validation | `solver.engine_role_incompatible`; `pf_ProblemInput_Adversarial_Tests`, `pf_EngineHighs_Parity_Tests` |
| Engine failure maps onto existing rows | **BUILT** | section 4; no CSV row added |
| Warm start under highs | **NOT BUILT** | `caps()` reports false; correctness over speed |
| `engine cuopt`, `kind gpu` | `engine cuopt` **EXECUTES** where its probe passes (E3: refused, byte-identical, where it does not), at the roles it is legal at, LPs only (`caps().mip` false); a price child on cuopt needs a certifier that proves or `best_effort` (`solver.price_engine_cannot_prove`, cuopt1); `kind gpu` is not this row's (a warning, `solver.gpu_capability_unverified`, where the placement does not require `gpu`) | the four real-cuOpt lanes, registered since cuopt1 (label `cuopt`), measured on one machine (host A: WSL2, RTX 5090); docs/design/engine_cuopt.md |
| Per-node provenance (`engine`, `terminationStatus`, `proofStatus`) | **NOT BUILT** | no producer sets them (W0 s2.7) |
| A leaf's declared `engineTimeLimitSeconds` (limits2, 19.B24) | **EXECUTES** at a remote price leaf, through `pf_SolverEngineBackend::timeLimitSeconds`: HiGHS `time_limit` (MIP verb), Cbc `setMaximumSeconds` on elapsed time (a limited tree on the foreign container), SYMPHONY `time_limit` (set and restored around the search), Clp `setMaximumWallSeconds` (the foreign container's copy); the stop reported as `timeLimit` | `pf_e2e_limits-engine-highs`, `-cbc`, `-symphony`, `-clp` (2000-2273 ms against 22-218 s unlimited); `pf_SolverEngine` (`testTheRequestedTimeLimitIsHonoured`, 1.00-1.01 s on each engine) |
| A time limit on HiGHS's LP verb (limits2b, 19.B36) | **EXECUTES**: `solveLp()` sets `time_limit` when the field is set (one hunk at its options site); the stop is reported as on the MIP verb (`out.timeLimit` at `kTimeLimit`) | `pf_e2e_limits-engine-highs-lp`: the dense LP leaf stops at about 2041 ms, `status=unknown`, the round fails `termination=time_limit` and the block is substituted |
| The request's limit on SYMPHONY's LP verb, on Cbc's tree over a Clp-held model, and on the probes | **EXECUTES**: `pf_Engine_Symphony::solveLp()` sets and restores `time_limit` as its MIP verb does (a continuous price model under the default engine stops at its declared limit: `pf_SymphonyLpHonoursItsLimit`); `pf_Engine_Cbc`'s one tree, over either container, takes `setMaximumSeconds` when a limit is requested (`pf_CbcClpHeldTreeHonoursItsLimit`; no caller of the Clp-held arm requests one today); the probe that decides a finished search with no solution (Cbc) or `kUnboundedOrInfeasible` (HiGHS) runs both its solves under what the request's limit leaves (`pf_EngineLimitLeft`), and a probe the limit ended is `Unknown` with `timeLimit` set (`pf_CbcProbeKeepsToTheRequestsLimit`, `pf_HighsProbeKeepsToTheRequestsLimit`) | `pf_EngineRules_Tests` |
| A RESOURCE leaf's declared `engineTimeLimitSeconds` (limits2b, 19.B36) | **EXECUTES** where the engine honors the field: the child reads `pf.limits.engineTimeLimitSeconds` beside its engine name and hands it to its recourse solve; a stop is a failed solve (no cut), `termination=time_limit; limit_seconds; limit_source`, the resource master's policy deciding; the master's response wait derives from it | `pf_e2e_limits-engine-resource` (highs, 8 s: round 2 stops at 8.1 s, abort exit 9, the wait derived 20 s). HiGHS 1.15.1 stopped inside an infeasibility proof has answered `infeasible` with no dual ray (1, 2 and 3 s limits on the same child), which the child reports as a failed solve |
| A certification re-solve's time limit | **NOT BUILT** (by rule: it must be exact) | Since hygiene1 (HY-8 a, B107) Clp's `solveLp()` sets `setMaximumWallSeconds` on its OWN container too, when a limit is declared, and after the solve sets back the stored wall limit as it was read -- exact where the container carried none (the stored -1; the only other setter in pf_Engine_Clp.cpp is on the copy); a container that already carried a deadline would get a later one back (Clp adds the wall clock to a value of 0 or more), and a throw from the solve would leave the limit set, the exact set-back being the Forward Ledger's (cuopt1; hygiene1 note (4)) (a resource child limited to 2 s stops at about 2.1 s, `termination=time_limit`, where it solved 15.6 s and was timed out at the derived 14 s); a container with no declared limit (the Benders master's LP) solves as it did. And (HY-8 b, B108) HiGHS's LP verb files a `kInfeasible` answered with a declared limit set, at or past it, and no dual ray as time-limited (unproven, `termination=time_limit`), never `primal_infeasible` |

---

## 7. Two defects this pass found by running it

Both were invisible to every inherited lane, because every inherited lane
resolves an engine that solves the caller's model.

**The price child published nothing.** `sol_ptr = m_OsiSymph.getColSolution()`
returned NULL after a HiGHS solve, and the existing guard caught it: the child
reported a failed solve rather than publishing a wrong column. That is the seam
refusing to invent evidence, and it is the *good* failure -- loud, immediate,
and correct. Fixed by section 3.2.

**The resource child suppressed its own optimality cut -- and this one returned
a WRONG ANSWER.** A second `getObjValue()` read, in the theta-bound skip test,
does not fail when the model is unsolved; it *decides*. It returned 0, zero is
`<=` any epigraph bound, so the child concluded its cut was already satisfied
and answered `no_cut`. The master ran out of cuts with the gap still open and
reported **44.0 as `feasible`** against an oracle of 40.0. Both cut families
were reachable, both engines dispatched correctly, and every engine stamp said
`highs` -- the only symptom was a number.

That is the failure mode this campaign's oracle discipline exists for, and it is
why `pfe004h` shares pf004b's oracle rather than carrying its own: an engine
that was wrong in the same direction as its own oracle would have passed.

---

## 8. What E3 and E4 add

1. **E3 -- `engine cuopt` and `kind gpu`.** The two remaining engine/kind
   refusals, retiring together per `workbench_contract.md`'s map. E2's role
   table is the shape they land in: a GPU engine is a role question as well as a
   link question, and `solverEngineAllowedForRole()` is now where that is said.
2. **E4 -- `solver.guarantee`.** W0 pinned `solver.guarantee_not_executed` as
   E4's to retire. [`engine_highs.md`](engine_highs.md) s2.2's status mapping is
   what an `exact_required` guarantee would be decided against, and E4 should
   make it *the* table rather than *a* table. The guarantee's fallback-engine
   role rule already reuses E2's table for free --
   `solver.guarantee_fallback_engine_role_incompatible` is decided against the
   same `solverEngineAllowedForRole()`.
3. **Per-node provenance.** `engine`, `terminationStatus` and `proofStatus`
   exist on the results envelope and no producer sets them. E2 makes the first
   one nearly free: the dispatch site already knows the engine name and already
   emits it per solve as `solver.engine_solve`. HiGHS is the natural first
   producer of the other two, because it is the engine with a real limit
   vocabulary. **Absent must keep meaning NOT OBSERVED.**
4. **Warm start under a non-Osi engine.** `caps()` reports it truthfully as
   absent today. A HiGHS instance held across rounds would forfeit the
   fresh-instance rule of section 2.1, so this needs a design decision and not
   just a member. The root's oracle, which is not a seam site, keeps its HiGHS
   object across revisions (section 2.1, its last paragraph); the seam's
   engines do not.
5. **The price child's failure diagnostics still name SYMPHONY.** The four-flag
   structured line must survive the seam byte for byte
   (`pf_SolverEngine.h`), and no lane asserts its text, so E2 left it
   byte-identical rather than spending a byte-stability guarantee. The engine
   that actually ran is in the `solver.engine_solve` stamp beside it. Worth
   revisiting in a pass that owns the assertion basis.
