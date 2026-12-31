# DESIGN_FAILURE_POLICY -- per-subproblem failure policy and application escalation

Pass 4, Phase B0. Written before any code in this pass was edited.

This memo exists because Pass 2 answered a question by default rather than on
purpose. The transition CSV says a failed reduced-cost publish resets the whole
solve to idle, while a silent peer degrades exactly one block and the solve
continues. Both mean the same thing to DIP -- no column came back for block B --
so the difference in outcome is not a description of the failure, it is an
unexamined choice about the response. And one response demonstrably cannot fit
all subproblems: for a block whose data is replicated, pricing locally with
DIP's CBC fallback is a fair approximation; for a block whose data exists ONLY
on the remote node, a master-side substitution yields a confidently wrong answer
rather than a degraded one.

---

## 1. Background, confirmed in source

Every claim below was read out of the working tree at Pass 3 (`0d577af`) before
the memo was written. Line numbers are from that tree.

### B1. Pass 1 established the reply-timeout path -- CONFIRMED

`pf_DecompApp.cpp:556-583`. The serial `solveRelaxed()` polls
`m_UtilizeCosts_ptr->getReady()` and, once `elapsedSeconds` reaches
`PF_SUBPROB_REPLY_TIMEOUT_SECONDS` (`:556`), calls
`recordDegradedBlock(whichBlock, subprobServiceId, "reply_timeout")` (`:562`),
raises `ev_subprob_solution_timeout` through
`m_SolverManager_ptr->raiseSubprobSolutionTimeout()` (`:571`), and returns
`DecompSolStatNoSolution` (`:575`). The comment at `:557-560` states the
consequence in as many words: "Returning DecompSolStatNoSolution makes DIP price
this block locally with CBC." (Since SEAM-1e, B74, the wait takes
`PF_SUBPROB_REPLY_TIMEOUT_SECONDS` bounded by the campaign's remaining results
window less a margin, `pf_ReplyDeadline.h`; the variable is the ceiling, not
always the wait.)

The batch path does the same thing per slot: `pf_DecompApp.cpp:1445` records
`reply_timeout` after `m_ReplyTable.waitForBlock()` returns anything other than
`Filled` (`:1435-1441`), and omits the block from `blocksAnswered`, which is
what leaves it to DIP.

That DIP then prices it internally is the acceptance gate at
`DecompAlgo.cpp:6372` (Pass 3 memo, M2): DIP runs its built-in IP solve unless
the application was exact **or** returned at least one column. Proven end to end
by `pf002 --degrade sub2`, green in this pass's Phase A.

### B2. Pass 2 implemented CSV row RMP-18 with ruling N3 -- CONFIRMED

`tests/fixtures/pf_solver_state_transitions.csv:19`:

```
rf_RmpSolverStateMachine,st_SENDING_REDUCED_COSTS,ev_reduced_costs_published_failed,,emit_failed_to_publish_reduced_costs_and_reset,st_NONE,,"26,29,33",Error bubble in diagrams; operationally resets to idle.
```

Transcribed at `pf_SolverStateMachine.cpp:99` with `toState = St::st_NONE`.
Raised by `pf_RmpService_Solver_Manager::raiseReducedCostsPublished(false)`
(`pf_RmpService_Solver_Manager.cpp:2440-2477`).

### B3. So today a silent peer degrades one block while a failed write kills the solve -- CONFIRMED, WITH ONE IMPORTANT QUALIFICATION

The qualification matters for the implementation and is easy to miss.

* **Serial path** (`PF_BATCH_PRICING=0`; deleted by seams2, S-1, D9 -- the knob
  is now refused at startup): one block per round, so a per-block
  write failure IS the whole round. `pf_DecompApp.cpp:503-505` raises
  `raiseReducedCostsPublished(reducedCostsPublishResult == 0)` and a non-zero
  result therefore lands `st_NONE`. B3 as stated holds exactly.

* **Batch path** (the default and, since seams2, the only path): a
  per-block write failure does **not** raise
  `ev_reduced_costs_published_failed`. `pf_DecompApp.cpp:1382-1402` marks that
  slot `TimedOut`, records `recordDegradedBlock(..., "publish_failed")`, emits
  `transport.write_failed`, and `continue`s. The round-level event is raised
  once, at `:1412`, as `raiseReducedCostsPublished(!publishedBlocks.empty())` --
  so `st_NONE` is reached only when **every** block's publish failed.

  This is a real, undocumented divergence between the two paths, and it cuts in
  P1's favor: the batch path has already converged the per-block write failure
  onto "no solution for this block this round". What it has NOT done is consult
  a policy about it. `pf_DecompApp.cpp:1481-1492` computes the round's terminal
  event from `filledCount == publishedBlocks.size()`, and a write-failed block
  is in neither count, so it silently never reaches
  `apply_missing_subproblem_policy` at all.

### B4. pf_MissingSubproblemPolicy is a single process-wide value with only Ignore implemented -- CONFIRMED

`pf_SolverStateMachine.h:69-74` declares `{Ignore, Retry, Fail}`. The value
lives at `pf_RmpService_Solver_Manager.h:212-213` as one non-atomic member
defaulted to `Ignore`. `actionApplyMissingSubproblemPolicy()`
(`pf_RmpService_Solver_Manager.cpp:2833-2878`) resolves `Ignore` to
`st_RUNNING_SOLVER` and answers `Retry` and `Fail` with
`UnsupportedOperation` and `m_ActionStatus = 1`.

**Finding that resolves P2's `Fail` question.** `setMissingSubproblemPolicy`
(`pf_RmpService_Solver_Manager.cpp:2547`, declared at
`pf_RmpService_Solver_Manager.h:436`) has **no caller anywhere in the tree** --
`git grep` over all `*.cpp`/`*.h` returns the definition and the declaration and
nothing else. No caller depends on the name `Fail`. Per P2, `Fail` is therefore
**removed in favor of `Abort`** rather than retained as an alias. The removal
is safe by construction: the only way to select a policy was a setter nobody
called, so no configuration, no test and no service main can be broken by it.

### B5. Under batch pricing a dead block burns one full reply timeout every round -- CONFIRMED

Pass 3 C3 measured 7 rounds x 5 s for one killed service, and the Phase A
degrade run in this pass reproduces it: `mean round span 5003937 us` over 7
rounds, wall clock 37 s, against 2 s for the healthy run.

**Ruling adopted (this memo decides it explicitly, as required).**
Round-skip is **part of Substitute's definition**, **ON by default**:

> Once a block has been resolved by Substitute in a given solve, that block is
> not published to again for the remainder of that solve. Its cause is recorded
> **once**, at first substitution. The skip itself is recorded in the P3
> provenance record as `roundSkipped: true` on that block's entry, together
> with `firstRound` and `roundsSkipped`.

Rationale, and the cost of it stated plainly: this converts one full reply
timeout per round into one reply timeout per solve -- on pf002 with a dead sub2,
7 x 5 s becomes 1 x 5 s. It **forecloses mid-solve recovery**: a subproblem that
comes back at round 4 will not be asked again until the next submission. That
trade is right for Substitute specifically, because Substitute has already
declared that a master-side approximation of this block is acceptable; spending
a timeout per round to maybe re-acquire a peer whose approximation you have
already accepted buys little. It would be the wrong default for `Retry`, which
is why round-skip is scoped to Substitute and not made a global setting.

An escape hatch is provided for operators who want the old behavior:
`PF_SUBSTITUTE_ROUND_SKIP=0`. It is documented, defaulted to `1`, and reported.

### B6. The `pf_ProblemInput` / `pf_ProblemGraph_Builder` configuration site -- CONFIRMED, WITH A CORRECTION TO THE BRIEF'S PREMISE

The brief's P5 says `pf_problem_definition.v1` "already carries `PF_*`
percent-encoded attributes per node". **It does not.** `git grep` for `PF_` over
`pf_ProblemGraph_Builder.cpp`, `pf_ProblemInput.cpp` and
`pf_problem_input.schema.json` returns nothing; there is no percent-encoded
`PF_*` node-attribute convention in the schema. What the schema does carry per
node is a typed `services` map keyed by `pf_ServiceRole`
(`pf_ProblemInput.h:214`) whose value type is
`pf_ProblemServiceBindingSpec` (`pf_ProblemInput.h:200`), and a free-form
`metadata` string map used throughout `examples/Pf_002.problem.json`.

The correct siting for the policy attribute is therefore
`pf_ProblemServiceBindingSpec` -- the per-node, per-role binding -- as an
optional `missingPolicy` member, additive to the schema. That is the same
granularity the brief asks for ("per subproblem, keyed by subproblem id") and it
is where the subproblem's identity already lives.

**Version implications, stated explicitly as P5 requires.** The change is purely
additive: a new **optional** property on an existing object, with the built-in
default applying when it is absent. Existing `pf.problem_definition.v1`
documents therefore remain valid and produce byte-identical behavior. The
schema version string **stays `pf.problem_definition.v1`**; no bump. A bump
would be required only if the property were made mandatory, if an existing
property's type or meaning changed, or if omitting it stopped meaning
"Substitute" -- none of which happens here.

### B7. Which submission path the e2e harness actually drives -- LEGACY

`tests/e2e/run_scenario.sh:441` copies `app/Pf_00N.zpl` to `app/Pf.zpl` and
`:537` launches `pf_App` with no `--problem` argument, so
`pf_Submit_Flow::selectsGeneralizedPath()` is false and `App.cpp`'s hardcoded
demo runs. Every service id is static, read from a staged `.ini`
(`App_Subprob_Service.cpp:71`): sub1 = 10058, sub2 = 10048, sub3 = 10038.

Consequence for Task 0's `--policy`: the generalized attribute cannot be
injected, because the harness never builds a `pf.problem_definition.v1`
document. `--policy NAME=VALUE` therefore uses the **per-service env override**,
`PF_SUBPROB_POLICY_<serviceId>=VALUE`, with the harness resolving `sub2` to
`10048` by reading the staged `sub2/pf_Subprob_Service_Id.ini`. This is not a
harness-only shim: it is a first-class configuration mechanism with its own
precedence slot (see P5 below), documented for operators.

---

## 2. The rulings, mapped onto real code

### P1. The response is determined by the subproblem's configured policy, not by which mechanism failed

**The converged internal outcome.** A new value type,

```cpp
struct pf_NoSolutionOutcome
{
    int                blockId;
    unsigned long long subprobServiceId;
    pf_NoSolutionCause cause;      // ReplyTimeout | WriteFailure | ReportedFailure
    unsigned long      iterCount;
    long long          waitedMilliseconds;
    std::string        detail;
};

enum class pf_NoSolutionCause { ReplyTimeout, WriteFailure, ReportedFailure };
```

Three mechanisms raise it; one function consumes it.

**The exact code sites that raise it** (as required by the memo's contract):

| # | Mechanism | Site (Pass 3 tree) | Cause |
|---|---|---|---|
| 1 | reply timeout, batch | `pf_DecompApp.cpp:1435-1456` (`waitForBlock() != Filled`) | `ReplyTimeout` |
| 2 | reply timeout, serial | `pf_DecompApp.cpp:556-583` (elapsed >= timeout) | `ReplyTimeout` |
| 3 | lost reply (empty reply: see "The empty reply" below -- since empty1 it is not a failure mechanism) | `pf_DecompApp.cpp:935` (`buildVarForBlock` empty, the TI-F hook's claim only), `:1462` (`getCosts` false) | `ReportedFailure` |
| 4 | write failure, batch, per block | `pf_DecompApp.cpp:1382-1402` (`publish() != 0`) | `WriteFailure` |
| 5 | write failure, serial | `pf_DecompApp.cpp:497-516` | `WriteFailure` |
| 6 | request could not be built | `pf_DecompApp.cpp:1344`, `:1356` | `WriteFailure` |
| 7 | reported subproblem failure | NEW: `PF_SERVICE_STATUS` with `code = solver.invalid_result` and `scope = subproblem:<id>`, folded into the reply table | `ReportedFailure` |

**The empty reply (empty1, B11).** A reply is a POINT. The origin -- a
pricing optimum of x = 0, "choose nothing" -- is a legal point with cost 0,
and every producer sends it as ONE explicit zero entry on a real column of the
block (`pf_LocalPricing.h`, `pf_PackOrigin`): a leaf, a local block, a
price-directed mid (the first interface name), and the price face of a
Benders mid, which always sent its zero interface columns. The master drops
the zero as it drops every zero (`pfIsZero`, the one tolerance, XX-044) and
files the empty-support `DecompVar_Point` DIP's own fallback builds for the
same point; DIP decides whether it improves, and the block is not degraded,
substituted or priced locally because of it. A FAILURE is a NOTICE and only a
notice: a child that has no point -- the engine proved infeasible, returned
no primal, failed, or (the leaf's "The <engine> engine returned no values for
this subproblem") solved optimally with no column to name -- publishes
`solver.invalid_result` and NO reply, never both, so the reply-versus-failure
race B11 named has nothing to race. The notice parks a `ReportedFailure`
outcome, so a mid's failure reaches `pf_ApplyMidChildRule()` (SP-F6, B51:
Abort by default) and a leaf's takes the leaf policy (Substitute by default,
Abort under `PF_MISSING_SUBPROB_POLICY=abort`). The one reply that still
arrives empty is the claim `PF_PRICING_FORCE_FALSE_EMPTY` manufactures (TI-F):
`buildVarForBlock()` declines it as before and records `empty_reply`, so the
test hook stays one-directional; filing it as the origin was measured to put
an infeasible column into pfe006 and loop pfe006-escalate (empty1 s3).

All seven funnel into `pf_RmpService_Solver_Manager::recordNoSolution(outcome)`,
which appends to a per-round list. The list is drained by
`actionApplyMissingSubproblemPolicy()`.

**CONFLICT WITH THE RUNNING SYSTEM -- stated with evidence, as the memo is
required to do.**

The A3 mechanics the brief specifies -- "route the write failure into the SAME
parked-until-resolved policy machinery the reply timeout already uses" -- are
implementable for every case **except one**, and the exception is a property of
the frozen table rather than of the code.

The only `policy_dependent` row in the fixture is line 26:

```
st_WAITING_SUBPROB_SOLUTION, ev_subprob_solution_timeout, policy=retry|ignore|fail,
    apply_missing_subproblem_policy, policy_dependent
```

Reaching `st_WAITING_SUBPROB_SOLUTION` requires `ev_reduced_costs_published_ok`
(fixture line 18). There is no row from `st_SENDING_REDUCED_COSTS` to the policy
hook. Therefore:

* **Per-block write failure while at least one other block published** (the
  realistic multi-block case, and the only one the scenarios can produce): the
  round already reaches `st_WAITING_SUBPROB_SOLUTION` on the successful
  publishes, so the write-failed block's outcome is carried to the round's
  terminal event, `ev_subprob_solution_timeout` is raised instead of
  `ev_all_subprob_solutions_received`, and the policy hook resolves it. **No
  table change, no fabricated event.** This is P1's convergence, implemented
  exactly as specified.

* **Whole-round write failure (zero blocks published)**, which is also every
  serial-path write failure: the machine is in `st_SENDING_REDUCED_COSTS` with
  no honest route to the policy hook. Dispatching
  `ev_reduced_costs_published_ok` to get there would assert a publish succeeded
  that did not, which is precisely the class of lie F25 was about. **Row RMP-18
  therefore stands for this case and the solve resets to `st_NONE`.**

  Under a `Substitute` policy that is more aggressive than the policy asks for.
  It is recorded as a KB gap rather than papered over: **the table needs one new
  row**,

  ```
  st_SENDING_REDUCED_COSTS, ev_reduced_costs_published_failed,
      policy=substitute|retry|abort, apply_missing_subproblem_policy, policy_dependent
  ```

  to complete P1 in full generality. Adding it is a fixture change, which R6 and
  the Task 0 brief both forbid in this pass. Listed in the report's Follow-ups.

  **Amended by SP-F4 (S-005).** A batch round in which every block has already
  been substituted used to reach this row too: the loop skipped every block,
  nothing was published, and the round was reported as a whole-round publish
  failure although no write had been attempted. The machine reset to
  `st_NONE`, the `ev_generated_decisions` raised when DIP returned was illegal
  there, and the campaign published no envelope. Such a round is not a write
  failure; it has nothing to ask. `pf_DecompApp::solveRelaxedAll()` now counts
  the dispatchable blocks before the round's cycle begins, and when the count
  is zero it records each block's skipped round, raises no machine event, and
  returns `DecompSolStatNoSolution`, so DIP prices every block itself and the
  campaign ends at row 83 like any other. The gap above is now only the
  genuine case: a whole-round write failure under a non-Abort policy.

This conflict does **not** trigger the MEMO STOP-RULE. The stop-rule fires if
P1's convergence cannot be implemented without touching `solveRelaxed`'s
column-construction math (it is not touched -- the convergence lives entirely in
the publish/collect scaffolding and in the solver manager), or if Substitute's
envelope record needs an IDL change beyond Task 4's single appended topic (it
does not -- the envelope is JSON inside `OVERALL_RESULTS.payload`, which
`Messenger.idl:365-402` explicitly designs to grow without an IDL change).

**Ruling: PROCEED.**

### P2. The policy set

```cpp
enum class pf_MissingSubproblemPolicy { Substitute, Retry, Abort };
```

| Value | Meaning | Machine resolution |
|---|---|---|
| `Substitute` | Price the block locally via DIP's per-block CBC fallback and continue. Today's timeout behavior. **DEFAULT.** Includes round-skip (B5). net4b's FI-D lane `pf_e2e_fi_lying_child` (a leaf that adopts, says so and never replies) proves the reply limit still bounds a child the liveliness lease cannot see, and that this round-skip follows. net4e's FI-A lane `pf_e2e_fi_k1_terminal_failure` (a policy block's leaf reporting a solver failure at the terminal round of a K = 1 campaign) proves the same resolution at the terminal: the block is degraded `reported_failure`, priced by `dip_cbc_fallback`, no claim and no rider exists for it, the control's claim is certified, the round is stamped `terminal_settle` with the failed block counted as no claim, and the campaign ends optimal at z* with exit 11 (completed degraded). | `st_RUNNING_SOLVER` |
| `Retry` | `Retry{n, backoffMs, then}`; `then` is `Substitute` or `Abort` and applies once `n` re-publishes are exhausted. | `st_WAITING_SUBPROB_SOLUTION` while retries remain; otherwise `then`'s resolution |
| `Abort` | Terminate the solve, return control to the application with a structured cause. | `st_NONE` |

net4b (19.D5; the owner's Q1): a wait that the DDS liveliness LEASE ends -- the
awaited child's writer unmatched (a dead process) or its lease expired (a frozen
process, an unplugged host) -- is resolved by this same set, as `ChildrenNotReady`
at the readiness barrier and as `ReplyTimeout` in a round, with the degraded
reason `peer_lost` (the `PeerLost` rows of the cause table below); a child whose
writer handle was never learned is still the window's, and a child that is alive
and silent is still the limit's.

`Ignore` is renamed to `Substitute`. The framework is not ignoring anything; it
is substituting an approximation, and the honest name is what lets a user reason
about whether that is acceptable for their block. `Fail` is **removed**, not
aliased -- see B4 for the evidence that nothing depends on the name.

**OPEN QUESTION, recorded and deliberately not resolved in this pass.** Whether
`Substitute` should remain the SHIPPING default for the COIN-OR release is a
product decision, not an engineering one. The two positions:

* *Keep Substitute.* Backward compatible; a solve that would have produced an
  answer still produces one; P3's provenance means the approximation is never
  silent even though it is default.
* *Switch to Abort.* Fail-fast; a distributed solver that quietly substitutes a
  master-side approximation for a block the user believed was solved remotely is
  a correctness hazard in exactly the deployments the framework is for, and a
  default that is safe only because a downstream reader remembers to check
  `provenance.pricing` is a default that will burn someone.

Either way P3's provenance is the mitigation. **The default is NOT changed in
this pass.**

**BH3-D (S-001): SUBSTITUTE IS INVALID WHEN THE CHILD IS A MID, and this is
narrower than the open question above rather than an answer to it.**

The open question asks whether Substitute is the right DEFAULT. This is a
statement about where it is SOUND AT ALL.

Substitute prices a block from DIP's local copy of it -- the rows the parent's
own compile unit holds for that child, its STUB. For a LEAF the stub IS the
child's model: a leaf's staged unit is the parent's stub prefaced to the leaf's
own template, so the two row sets coincide and the surrogate is a fair, and
honestly recorded, approximation. That coincidence is why the price path could
substitute at all, and it was never a general property -- it was a property of
depth 2.

For a MID it fails. The mid's subtree adds rows the parent's copy never had --
its own coupling rows, its children's one-choice rows, its cap -- so the stub is
a strict RELAXATION of what the mid can realize, and pricing from it manufactures
columns the child could not have proposed. The master keeps the cheapest of them
and calls the answer optimal. MEASURED: `d3-dwdw-symphony` reported
`optimal 4.0` against a hand-enumerated optimum of 6.0, and the column that did
it is one the mid's own cap forbids. That is a **confidently wrong** answer, not
a degraded one -- the same distinction, reached by a different route, that makes
Substitute invalid for a RESOURCE child (N5), where the argument is the absence
of any local surrogate for a cut.

`pf_PolicyIsValidForMidChild()` in `pf_FailurePolicy.h` states the rule, beside
`pf_PolicyIsValidForResourceChild()`, and `pf_MidSubstituteRefusalText()` spells
the refusal once. `pf_FailurePolicy_Tests::testMidChildRejectsSubstitute` pins
both.

**STATUS (SP-F6, B51): THE RUNTIME OVERRIDE IS WIRED. A MID CHILD IS NEVER
SUBSTITUTED.** The builder stamps every master whose boundary child is a mid --
a root or a mid alike -- with `pf.children.mids`, the `|`-separated service ids
of those children. The RMP manager reads it on every solve and hands the set to
`pf_FailurePolicyTable::setMidChildren()`, and `resolve()` passes each mid
child's spec through `pf_ApplyMidChildRule()`: the built-in default becomes
`abort` with source `mid_default`; an explicit `substitute` (today only the
environment can ask: `PF_SUBPROB_POLICY_<id>` or `PF_MISSING_SUBPROB_POLICY`,
since no document option reaches the table -- B39's
`boundary.option_not_applied`) is REFUSED at resolve time with
`configuration.mid_child_policy_invalid` ("policy substitute is invalid for mid
child <id>: the parent holds only the mid's stub, a relaxation of its
subtree") and falls back to `abort`; `retry` keeps its retries with `abort` as
its terminal disposition. A leaf child is unchanged. Because only the
environment can configure the policy, the runtime rejection is the whole of the
rule: there is no document-level refusal to add to the reviewer.

The hole this closes was measured (SP-F6, `d3-state-infeasible-mid` with a 5 s
reply deadline): a mid that timed out was substituted by the root's stub for
it, `P0[1048,x1..x3]` with one row, and the campaign reported `optimal 4.0`
with `pricing: mixed` where the problem is infeasible. The same probe now ends
`error`, exit 9, `serviceErrors` naming `subproblem:1048` with
`policy=abort; source=mid_default`, in the 5 s the deadline takes. The
resource path is unchanged: its children already default to Abort.

What a mid's failure does now is P6b's last paragraph: the mid publishes one
routed record, the parent resolves `abort` for it (or the infeasible verdict,
when the mid completed a proof), and the run ends in milliseconds rather than
at the parent's reply deadline.

**The cause a mid child's failure names (mid1, ruling D10).** A mid publishes
NO column without a feasible incumbent: an inner campaign that ends -- by
`innerSolvePolicy`'s cap, a limit, a stall or any engine status -- without one
fails its parent's request through the same one record, and its detail names
the cause, `mid.no_incumbent`, after `termination=<inner status>`
(`pf_MidNoIncumbentMessage()`, `pf_FailurePolicy.h`; codes.md). The rule above
decides it exactly as any mid failure: `abort` by default, `retry` keeping its
retries with an `abort` terminal. Before mid1 a capped price mid's record said
"the inner campaign produced no answer" and a capped resource mid did not fail
at all: it handed up an all-zero column (RV-009). The cap itself no longer
causes this. It counts from the first feasible incumbent and is deferred when
a capped campaign ends before one (mid_node_runtime.md 4.4a).

The two items below are the history of why this was blocked; the validator
half remains unwired for the reason given, and no longer matters to a run,
because the runtime refuses what the validator would have.

* *The validator* belongs in `pf_ProblemGraph_Builder`'s mid coupling pass, which
  is the first place "this boundary's child is a mid" is a fact rather than a
  guess (the code comment there says exactly what to add). It is not wired
  because a shipped fixture names `substitute` on a mid child --
  `tests/fixtures/pf005x/Pf_005x.problem.json:163`, boundary `plant_to_line_m` --
  and its own note argues the case: *"onMissingSubproblem is substitute
  deliberately: it is legal on a price boundary, it is what pf005x-degrade
  exercises when M aborts, and Sub_01.zpl's replication row is what makes it
  sound."* Whether a replication row in the stub really does make substitution
  sound for that mid, or whether the fixture should move to `abort` and the
  degrade lane be re-authored, has to be decided before the refusal can land.
  *(HYG: SP-F6's B51 made the runtime answer this at the root -- a mid child is
  never substituted, whatever the fixture names -- and the owner ruled the lane
  follow, spf6c Q1. pf005x-degrade now asserts the ABORT shape: app exit 9,
  status `error`, `serviceErrors` scoped `subproblem:1048` with
  `policy=abort; source=mid_default`, `substitutedBlocks` empty. The fixture
  still names `substitute`; the codec refusal is still not wired.)*
* *The runtime override* -- a `mid_default = Abort` mirroring the existing
  `resource_default` -- needs the parent to know which of its child services are
  mids, and IT DOES NOT. `pf.mid_sub_half` is stamped on the mid's SUB HALF,
  which is never published to the parent (`mid_node_runtime.md` s3), and s1
  records the parent's symmetry as a feature: *"The parent therefore records its
  association for a mid child through exactly the same call it uses for a leaf,
  and prices both through one code path."* Wiring the override needs a new
  parent-side signal, which is a wire/attribute change rather than a policy one.

Until both land, the rule is enforced only by the OTHER half of column
provenance: `InitVarsLimit=0` removes the init-time source of stub-priced
columns, so a mid child is priced from its stub only when it actually fails to
answer.

**Retry: reconciliation with Pass 1's monotonic stale-price guard, as required.**

Pass 1 made the subproblem side drop a price message whose `iterCount` it has
already seen. A re-publish at the same `iterCount` is therefore dropped **by
design** if the subproblem received the original. This has sharp consequences
for which causes `Retry` can help:

| Cause | Does Retry help? | Why |
|---|---|---|
| `WriteFailure` | **Yes.** | The original never left the RMP, so the subproblem has not seen this `iterCount` and the re-publish is its first sight of it. The guard does not fire. |
| `ReplyTimeout` | **Almost never.** | Transport is `RELIABLE`, so under a live peer the original arrived; a re-publish at the same `iterCount` is dropped and the retry burns another full timeout for nothing. The single exception is a peer that **restarted** between the two publishes and so lost its high-water mark -- which is real, but is not a case the RMP can detect. |
| `ReportedFailure` | **No.** | The peer received the request, solved, and reported a bad result. Re-sending the identical reduced costs asks the identical question. |

**Therefore `Retry` applies to `WriteFailure` only.** For `ReplyTimeout` and
`ReportedFailure` it logs `UnsupportedOperation` with the reason above and falls
through to `then` immediately, rather than pretending to retry. A re-publish
carries **the identical reduced-cost vector at the identical `iterCount`** --
not a fresh iteration -- because the master LP has not moved between the failed
write and the retry, and minting a new `iterCount` would invalidate the
expected-reply correlation the reply table is holding.

**Does it fit inside the current pricing round without restructuring
`solveRelaxed`?** Yes, for `WriteFailure`, and only for it. In
`solveRelaxedAll` the publish loop (`pf_DecompApp.cpp:1330-1405`) and the
collect loop (`:1417-1480`) are separated by the round's publish-outcome event
at `:1412`. A bounded retry pass over write-failed blocks fits **between** them,
before any slot has been waited on: it re-publishes the already-built request
into the already-armed slot and, on success, moves the block into
`publishedBlocks`. No column-construction math is touched, no new state-machine
cycle is needed, and the collect loop is unchanged. **Retry is implemented**, on
those terms.

**net4b (row 19.D5; B33 CLOSED, net4a M1 (c) and M5 (a)): A CHILD ABSENT AT THE
READINESS BARRIER IS ABORT BY THE BUILT-IN DEFAULT WHATEVER THIS QUESTION
DECIDES.** A child that has not reported `state.module_adopted` when the
master's readiness window closes is a `ChildrenNotReady` outcome, and
`pf_ApplyChildrenNotReadyDefault()` (`pf_FailurePolicy.cpp`) forces a policy
whose source is `default` to Abort (source `children_not_ready_default`);
only a CONFIGURED policy (a document attribute, `PF_SUBPROB_POLICY_<id>`,
`PF_MISSING_SUBPROB_POLICY`) decides it as it decides every other cause.
Measured on one host (`run_scenario.sh --scenario pf002 --degrade sub1
--degrade-mode pre-solve`: `transport.children_not_ready scope=subproblem:10058`
at the 60 s window, `policy=abort; source=children_not_ready_default`, the
application's `serviceErrors` naming it) and across hosts (net4a M5 (a):
host B's leaf SIGKILLed inside the barrier, the same end 60 s after the
submission). The degraded profile of `tests/e2e/assert_scenario.sh` reads this
vocabulary under `--degrade-mode pre-solve` (its PRE-SOLVE ARM) and the reply
timeout's under `first-reply`.

### P3. Substitute is not always sound and the system must say so

Distinguishability lives in envelope **provenance**, never in the solver status.
`Optimal` is a mathematical claim about the model actually solved and stays
exactly as it is.

Added to `pf_ResultsEnvelope` (`pf_Results_Types.h`), additive, envelope version
string stays `pf.results_envelope.v1`:

```jsonc
"provenance": {
  "pricing": "distributed" | "mixed",     // "mixed" iff substitutedBlocks is non-empty
  "substitutedBlocks": [
    {
      "blockId": 1,
      "subproblemServiceId": 10048,
      "cause": "reply_timeout" | "write_failure" | "reported_failure",
      "mechanism": "dip_cbc_fallback",
      "policy": "substitute",
      "firstRound": 1,
      "roundSkipped": true,
      "roundsSkipped": 6
    }
  ]
}
```

Field-by-field contract:

* `pricing` -- `distributed` when every block was priced by its subproblem
  service; `mixed` when at least one was not. A caller can branch on this one
  string and never has to inspect the array.
* `blockId`, `subproblemServiceId` -- which block, and which service should have
  answered.
* `cause` -- the converged `pf_NoSolutionCause`, i.e. what went wrong.
* `mechanism` -- what was done instead. `dip_cbc_fallback` today; the field
  exists so a future substitution strategy is expressible without a schema
  change.
* `policy` -- the effective policy that produced the substitution, so a reader
  can see it was configured rather than accidental.
* `firstRound`, `roundSkipped`, `roundsSkipped` -- B5's ruling made visible.

Since notify2 (19.B38, NT-2) a root also lists a block a MID priced in place of
one of its own children, as the mid's answer named it: `blockId` is the root's
block of that mid, `subproblemServiceId` the child's, `cause`, `policy` and
`mechanism` as the mid recorded them; the round fields count the root's own
rounds, so such an entry keeps their defaults (`firstRound` -1, `roundSkipped`
false, `roundsSkipped` 0).

`degradedBlocks` (`pf_Results_Types.h:90`) is **retained unchanged** for
backward compatibility; `substitutedBlocks` is the richer, policy-aware record
and is what P3 requires. Since net4c (19.D5, NC-3; net4b NB4-7 (2)) a
`degradedBlocks` entry -- `{ blockId, subproblemServiceId, reason }` -- whose
reason names a LOST or ABSENT child (`peer_lost`, `children_not_ready`) also
carries `host`, the child's host as its `state.module_adopted` record named it
(`unknown` for a child that never adopted); every other entry carries no
`host`, and a document without the field reads as before (additive, the
envelope version unchanged).

**The diagnostic a degraded block gets is worded by the policy's OUTCOME
(TIDY-1, B56).** The collector records a degraded block (`recordDegradedBlock`)
whatever the policy then decides. Until TIDY-1, every entry got the same
envelope sentence, "block N was priced locally (degraded) because subproblem
service S returned <cause>". That sentence was false of a block whose policy
aborted the campaign (`lr-remote-abort`), and of a block a confirmed
infeasibility verdict decided (`d3-state-infeasible-mid`). The array is still
the record of what happened and is unchanged. Only the prose follows the
outcome:

* Substitute (and any block no Abort or verdict decided): the sentence above,
  unchanged.
* Abort, including a Retry whose `then` is Abort: "block N's subproblem service
  S returned <cause>; the missing-subproblem policy aborted the campaign".
* A confirmed verdict: no degraded sentence. The verdict's own sentence ("...
  the problem is reported infeasible") is the account.
* A Retry that succeeded never records a degraded block, so it has no
  sentence. A caller can now always tell 5.33-with-all-blocks-
priced-remotely (`"pricing": "distributed"`) from 5.33-with-block-2-substituted
(`"pricing": "mixed"`, one entry naming block 2). This is the F25 lesson --
"a correct number is not evidence that the distributed system produced it" --
applied to the results contract rather than to the harness.

### P4. Abort's escalation contract

On `Abort` the RMP must, in order:

1. Publish a `PF_SERVICE_STATUS` (Task 4) with
   `originServiceId` = the failed subproblem's service id,
   `code` = the converged cause's code (`transport.timeout`,
   `transport.write_failed`, `solver.invalid_result`),
   `scope` = `subproblem:<id>`, `correlationId` from the module's CID option,
   `recipient` = the RT return-to id when known else 0.
2. Ensure the results envelope reaches the app with
   `status = "Error"` and `serviceErrors` populated. The list is emitted sorted
   by scope, then code, ties in arrival order (SEAM-1c, B71:
   `pf_SortServiceErrors()`, on the price and resource envelopes and on the
   application's own collected list in its results document), so the same
   failures on the same input are always listed in the same order.
3. Leave the machine in a state from which a fresh submission is accepted --
   `st_NONE`, which is the machine's idle state and the entry point for
   `cmd_SETUP`/`cmd_SELECT` (fixture lines 2-3).

Application side: `pf_Submit_Flow` surfaces this as a distinct, non-timeout
outcome with its own exit code, so a script can branch on it.

**Honest reading of "a fresh submission is accepted", as the brief demands.**
Under the still-one-shot RMP loop (`App_Rmp_Service.cpp:488` -- an unconditional
`break` after `manage()`, marked `TBD: Temporary`), this means: the process
terminates cleanly with the failure published and the envelope delivered.
`st_NONE` is correct and is what a live constellation would need, but it is not
exercised as re-acceptance in this pass, because the service exits. True
re-acceptance on a live constellation arrives with Pass 5. Resubmission with an
altered topology is the APPLICATION's action; the framework's obligation ends at
returning a decision-grade account of what failed.

**Amended by SEAM-1a (B65): the ORDER in which item 3 is reached.** The abort
used to resolve the machine to `st_NONE` inside
`actionApplyMissingSubproblemPolicy()`, which runs on the campaign thread inside
DIP's pricing call (or the Benders collector). That same thread raises the
campaign's terminal event when the solve unwinds -- `ev_generated_decisions` at a
root, `ev_solver_failure` at a mid -- so the event always arrived at `st_NONE`
and was refused: one `state.command_rejected` per abort (hyg Q5). A thread cannot
be joined from itself, so the fix is the order, not a join. The policy's
resolution is still `st_NONE` (the INFO record says `resolved_state=st_NONE;
reached_on=terminal_event`), but the machine is left in `st_RUNNING_SOLVER`,
where DIP still is; `m_AbortRequested` makes every later pricing call decline at
its head (`solveRelaxedAll()` and, since SEAM-1a, the per-block `solveRelaxed()`
DIP falls back to); and the terminal event, raised as `ev_solver_failure` for a
campaign the policy aborted (`raiseSolveOutcome()`,
`raiseResourceCampaignTerminalEvent()`), takes the machine to `st_NONE` through
the table's own row 12. `actionEmitSolverFailureAndReset()` emits nothing on that
transition: the abort already published its record, its serviceErrors entry and
its envelope. No row, no envelope, no exit code and no decided time moved;
lr-remote-abort and V5 lost exactly their st_NONE refusals. The chaos knob
`delay_terminal_event_ms` (docs/design/chaos_mode.md) holds the terminal event
back so the wait is visible; `pf_e2e_lr-remote-abort_chaos` asserts it.

**Amended by SEAM-1b (B70): the same order on the infeasible-VERDICT path.**
`applyConfirmedInfeasibleVerdict()` (a proof completed below, SP-F6) also runs
inside `actionApplyMissingSubproblemPolicy()` on the campaign thread, and it used
to resolve the machine to `st_NONE` at once, so DIP's terminal event was refused
there: one `state.command_rejected` per confirmed-infeasible verdict
(d3-state-infeasible-mid, `trigger=ev_generated_decisions`, 7 ms after the
verdict; 1.5 s after it under `delay_terminal_event_ms:1500`). B65's rule now
applies to it: the verdict sets `m_AbortRequested` and the same
`m_AbortAwaitsTerminalEvent` flag (the verdict ends the campaign as an abort
does), the machine is left in `st_RUNNING_SOLVER`, the terminal event is raised
as `ev_solver_failure` and takes row 12 to `st_NONE`, and
`actionEmitSolverFailureAndReset()` emits nothing, because the verdict's
infeasible envelope (root) or its noted cause (mid) is already out. The verdict's
INFO record keeps what it says and adds `reached_on=terminal_event`. d3's
outcome, envelope, exit code and serviceErrors are unchanged; its refusals are 0.
The rider `fail_run` path (`failRunWithNamedClaim()`) does not share the shape:
it sets `m_AbortRequested` but leaves the machine where it is, so its terminal
event arrives in `st_RUNNING_SOLVER` as an ordinary one. The resource path has no
confirmed-infeasible verdict (`applyConfirmedInfeasibleVerdict()` returns false
there: a resource master's infeasibility is its own campaign's answer).

### P5. Configuration surface and precedence

Because the harness drives the legacy path (B7), the precedence chain has four
levels rather than three:

```
per-subproblem attribute  (pf_ProblemServiceBindingSpec.missingPolicy)
  >  per-subproblem env   (PF_SUBPROB_POLICY_<serviceId>)
  >  global env           (PF_MISSING_SUBPROB_POLICY)
  >  built-in default     (Substitute)
```

Every level is resolved once per solve, per subproblem service id, and the
resolved value and its source are logged so a run can be audited. Values are
case-insensitive: `substitute`, `retry`, `abort`, plus `retry:N`,
`retry:N:then=abort` for the compound form. `ignore` and `fail` are accepted as
deprecated aliases of `substitute` and `abort` with a warning, so an operator
who learned the Pass 2 names is not silently misconfigured.

Schema change is additive; version stays `pf.problem_definition.v1` (B6).

**LEVEL 1 OF THAT CHAIN IS NOT BUILT, AND THE DOCUMENT KEY THAT WOULD FEED IT
IS INERT (FP-1, LEDGER-1 Q5).** `pf_ProblemServiceBindingSpec` carries no
`missingPolicy` member; `pf_FailurePolicyTable`'s attribute map has exactly one
writer, the resource-default force in `pf_RmpService_Solver_Manager.cpp`, which
stamps `source = "resource_default"`. A definition may still write
`topology.boundaries[].options.onMissingSubproblem`, the schema still accepts
it, and the N5b refusal `boundary.substitute_invalid_for_resource` still reads
it to decide whether the DOCUMENT is valid -- but nothing carries the value past
validation. Whatever a document writes there, the policy the run uses comes from
`PF_SUBPROB_POLICY_<serviceId>`, then `PF_MISSING_SUBPROB_POLICY`, then the
resource-child default, then the built-in `Substitute`. The validator says so
out loud, as the WARNING `boundary.option_not_applied`, once per boundary that
sets the key. It is a warning and not a refusal because every document that
validated before FP-1 still validates; and it is a warning rather than a wire
because wiring the key would decide substitute-on-a-mid, which is the open
question s5 above records, by deleting one side of it.

### P6. Diagnostics are not a policy

"Investigate what went wrong" runs **always**, on every no-solution outcome, and
feeds the cause into the record the policy acts on. It never branches control
flow. The diagnostic record carries:

* which mechanism failed -- `reply_timeout` / `write_failure` / `reported_failure`;
* the subproblem's last known liveliness and heartbeat age (available once
  Tasks 1-2 land; `-1` until then, never fabricated);
* the elapsed wait in milliseconds;
* the iteration and the round.

Emitted as a `solver.pricing_diag` sibling record on stderr, and carried into
the provenance entry and the `PF_SERVICE_STATUS.detail` field.

#### P6a. One diagnostic per decision -- the echo (B6(a), ECHO)

`PF_SERVICE_STATUS` is a broadcast channel and a master is on it twice: it reads
it, and it writes to it. `recordNoSolution()` and `recordAbortEscalation()`
republish a child's failure with `originServiceId` set to **the child** -- the
record's subject, not its publisher -- so
`pf_Child_Status_Listener`'s own loop guard (`originServiceId != m_MyServiceId`)
does not catch them and they arrive back at the master's own arrival hook,
`pf_RmpService_Solver_Manager::onChildStatusArrived()`, as if more children had
failed. `pf_ReplyTable::routeFailure()` is idempotent for a repeat, so each
re-entry changed nothing -- and said so, at INFO, in the same words as the real
routing.

Measured on `tests/fixtures/lr/local_fail`'s `remote_infeasible` document under
`PF_SUBPROB_POLICY_10058=abort`: **one** leaf failure, **three**
`outcome=reported_failure_routed` lines, all carrying the identical
`(10058, iteration 2, solver.invalid_result)`, all on the DDS thread,
interleaved with the DIP thread's `recordNoSolution()` and
`recordAbortEscalation()`.

**The rule.** One routing decision per `(originServiceId, iterCount, code)`. It
is enforced by `pf_StatusEchoGuard` (`pf_ReplyTable.h`), consulted at the
arrival hook's entry -- above the price/resource branch, so both halves are
covered by one line -- and cleared by `retireDecompApp()`, because iteration
numbers restart with each campaign and, at a mid, with each inner campaign. A
dropped sample logs **nothing**: nothing is stale and nothing is wrong, so a
`transport.stale_reply` WARNING would be a false alarm and a second INFO would
be the noise this rule exists to remove.

**`transport.stale_reply` and its SEAM-1c sibling.** A child's stale-price
guard logs `transport.stale_reply` for a price that is not newer than the last
it accepted from the same module (the key already names the module; nothing on
the sample tells an early price from a stale one). Since SEAM-1c no campaign's
first price can be early: the master waits for every child's
`state.module_adopted` first, and a child that has not reported when the window
closes is named `transport.children_not_ready` -- the `ChildrenNotReady` cause
in section 3 -- instead of being published to (docs/design/readiness_barrier.md).

**Since ACK-1 (B46) the master never hears its own records at all.** A sample
this service's own writer published -- the republication of a parked outcome,
a mid's relay of a child record, a lifecycle record -- is for the application
and for the parent, never for this master. `pf_Child_Status_Listener` drops it
before it is queued or offered to the hook, keyed on the DDS publication
identity: `SampleInfo::publication_handle` names the writer. Since TIDY-1
(B55) the key is the service's status writer handle, compared as a value.
That handle is snapshotted at setup, when the solver manager hands the
`pf_ServiceStatus_Writer`'s `instanceHandle()` to the listener. It is the
service's one writer on the topic: `m_DataWriter` and `m_DataWriter_Status`
are one DDS entity, the second a `_narrow` of the first, and every
republication, relay and lifecycle record goes through it. Until TIDY-1 the
listener held a reference to the service's participant and asked it, on the
DDS thread, whether the handle was one of its entities. FLAKE-1 (flake1 Q2)
found that the participant's teardown pass runs unlocked against that call.
The listener now touches only an atomic it owns: no participant reference and
no participant lock. Measured: the sample's handle equals the status writer's
own (one `outcome=own_record_first` line per service, which since TIDY-1 prints
`matched_handle=`: 34 at the root, 53 at the pf003m mid), and the count is on
the stream at every campaign end (`outcome=own_record_dropped; count=N`): 1 on
`lr-remote-substitute` (the failure's republication), 2 on `lr-remote-abort`
(`recordNoSolution()` and `recordAbortEscalation()`), 3 to 5 per inner
campaign at the pf003m mid. The mid relay still carries every genuine child
record: on the pf003m cell_c1 run its `PF_MID_RELAY` lines went 14 -> 5, and
the nine that went were the mid re-relaying its OWN republications -- second
copies the parent already hears directly on the broadcast channel. The guard
stays as belt and braces; the echo it was built for no longer reaches it.

**Three things it deliberately does not do.**

* It does not drop anybody else's sample at the READER. Only what this
  service's own writers published is dropped there (above); every child's
  record is still queued before the hook runs, so `pumpChildStatuses()`, the
  drain's policy resolution and the mid relay see every child record, and no
  other consumer of the channel -- the application's envelope collector, a
  parent, a sibling, the conductor -- is a reader in this participant at all.
  Measured: the abort arm's `degradedBlocks[]`, `substitutedBlocks[]`,
  `serviceErrors[]` and `status` are identical before and after both passes.
* It does not suppress the PUBLICATION. What the master says about a failure is
  unchanged; only what it does with its own words coming back is.
* It covers a PAUSE only when the pause ANSWERS A REQUEST (SP-F3B, B41). The
  scope is a pure predicate, `pf_StatusEchoScope::covers(isSolverFailure,
  isPause, iterCount)` beside the guard in `pf_ReplyTable.h`; the guard itself
  is code-agnostic. A leaf's two request gates (the reduced-costs gate and the
  allocation gate) stamp their pause record with the request's `iterCount`,
  the drain records that iteration on the Paused outcome, and
  `recordNoSolution()` republishes it with the same triple -- so the master's
  own pause echo is keyed out exactly as a failure's is. Measured on
  `run_nested.sh --pause-when before-submit`: one request-gate pause, one
  `outcome=pause_routed` line, and none from the echo. A pause or resume
  COMMAND ACK is not covered: it answers no request, so it carries `0`, and
  two genuine acks of one child -- pause, resume, pause -- share the triple
  `(child, 0, state.subproblem_paused)`; keying them would drop the second
  pause and strand the master behind its full reply deadline, the one thing
  the arrival hook exists to prevent.

  **An ack is STATE, not an outcome, unless it released a live request
  (ACK-1, B46).** The hook asks the reply table whether the block has a
  request OUT (`pf_ReplyTable::outstandingIteration()`: an Armed slot, and
  its iteration N). If it has, the ack is that request's answer: the hook
  records the promotion block -> N, registers `(child, N, paused)` with the
  guard (so the leaf's own request-answering pause for N, or any echo of it,
  routes nothing), retires the slot as Paused and logs `outcome=pause_routed`
  at iteration N; the drain parks ONE outcome at N for it. The retirement
  names N (`pf_ReplyTable::retireRequest()`): where the collector has taken
  the reply and armed the slot for N+1 between the hook's question and its
  retirement, nothing is retired -- a pause for one request never retires
  the next. If it has not --
  the pause landed before the campaign, between rounds, or after the request
  was already answered or retired -- nothing is retired, the hook logs
  `outcome=pause_ack_observed` and the drain `outcome=pause_ack_not_parked`,
  and nothing is parked. **A stale request-answering pause retires nothing**:
  for `iterCount` != 0 the hook gates on `matchesOutstanding()` exactly as the
  drain and the resource arm do (`outcome=pause_not_outstanding`), so a pause
  from a prior round, a prior inner campaign, or for a request a column
  already answered never retires a live slot. Measured on
  `run_nested.sh --pause-when before-submit --pause-target cell_c1` (C1, the
  mid's child, four inner campaigns): pause routing `[1, 7, 11, 15]` -- one per
  request the leaf answered, none at 0, none re-admitted -- where it was
  `[1, 0, 0, 7, 0, 0, 0, 1, 11, ...]` (25 lines) before; paused parks per inner
  campaign `[1, 1, 1, 1]` where they were `[2, 3, 4, 6]`. The ack that
  released a live request is READ-PROVEN only: no runner mode reaches it
  (`--pause-when mid-solve` loses the race the runner's header records).
* On the RESOURCE path a pause is decided off the response slot (SP-F3B,
  B40). The hook retires the child's `pf_ResponseTable` slot with
  `pf_ResponseRetireCause::Paused` on arrival, the Benders collector drains
  `pumpChildStatuses()` before it calls a missing cut a timeout, and
  `reportedPause()` gives it the cause and the measured wait: the outcome is
  `paused`, never `reply_timeout`, and the resource default (abort) ends the
  campaign with a `state.subproblem_paused` service error. A slot retired for
  a reported failure keeps that cause, so one failure is one decision.

#### P6b. A child's infeasibility proof is a claim, not a verdict (SP-F3, S-007)

A leaf whose engine PROVES its pricing subproblem primal infeasible reports a
`solver.invalid_result` whose detail says `termination=primal_infeasible`
(SP-F1's grammar, `pf_SolverFailureDetail.h`). That proof is about **the
child's model**. The block the master's DIP prices is the master's own copy,
and the two need not agree: on `tests/fixtures/lr/local_fail` the child 10058
proves its staged unit infeasible while the master's copy of the same block is
feasible, and under `substitute` the run converges to the optimum by pricing
the block locally.

**The rule.** The drain records the claim against the block (an INFO
`outcome=infeasible_claim_recorded` line on the master's stream, nothing on the
wire) and changes nothing else: the outcome is parked as a
`reported_failure`, the policy resolves it, `substitute` prices the block
locally and `abort` ends the run, exactly as without the claim. The run is
reported **infeasible** only when the master's own pricing of the same block
ends in DIP's solver-status exception -- `CBC solver 2nd status` from
`DecompSubModel::solveAsMIPCbc`, identified by those three strings, thrown
while DIP was pricing a substituted block its child claimed (the block DIP last
asked `solveRelaxed()` about). Then the envelope says `status: infeasible`
(pf_App exit 2), objective and bound 0.0, no `serviceErrors` entry (a proof is
not an escalation), the provenance arrays as they are, and one diagnostic:
"block N (subproblem service S) proved its pricing subproblem infeasible at
iteration I, and the master's own pricing of the same block ended in DIP's
solver-status exception; the problem is reported infeasible".

Two residuals, accepted. (i) The exception does not carry CBC's secondary
status: DIP throws it at the root for status 1 (infeasible) and also for 5, 6,
7 and -1, so a claimed block whose master copy is, say, unbounded (7) would be
reported infeasible. (ii) A batch-answered block that DIP falls back on without
calling `solveRelaxed()` would be attributed to the last block asked. No lane
or ladder row reaches either. The exception without a claim on that block is
still `solver.external_exception` and `status: error`.

**The root decides; a proof may be completed below; a leaf's claim is still
re-proved by the root (SP-F6, S-005 step 8d).** A mid cannot hand its parent a
block the parent could re-prove: the parent's block for a mid is its stub, a
relaxation of the subtree, and the stub is feasible where the subtree is not
(measured on `d3-state-infeasible-mid`). But the mid can complete the proof
itself, exactly as the root does for a leaf: when the mid's own DIP pricing of
a substituted block its leaf claimed infeasible ends in the same exception,
two independent solvers have said it one level down. A pricing block with no
feasible column is infeasible whatever the duals, so the subtree is infeasible
and so is every problem above it.

So every inner-campaign terminal of a mid -- DIP's exception, an abort
escalation at the mid, RMP-18, the iteration ceiling, a resource campaign that
produced no allocation -- ends in ONE `PF_SERVICE_STATUS` record from the mid's
upward face (`publishMidFailureRecord()`), published whatever `returnScopes`
says: origin the mid's own service id, category `solver`, code
`solver.invalid_result`, scope `subproblem:<mid>`, iterCount the parent's
request iteration, and detail `the mid's inner campaign failed; engine=<e>;
termination=<t>[; proof=confirmed]; <message>; rmp_id=<the mid's rmp>;
iteration=<n>`. The termination is the path's own: `primal_infeasible` with
`proof=confirmed` when the predicate SP-F3 uses (factored as
`infeasibleClaimHolds()`) holds at the mid, `unknown` for any other exception,
`aborted`, `write_failed`, `iteration_limit`, or the resource campaign's status.
The parent's hook routes it like a leaf's (`reported_failure_routed`), the
drain records any claim with its proof, and the policy action checks the proof
BEFORE resolving any policy: `confirmed` ends the campaign `infeasible` at a
root (bounds 0.0, no `serviceErrors`, exit 2, diagnostic "block N (mid service
M) reported its subtree infeasible: its child S proved block K infeasible at
iteration I and the mid's own pricing confirmed it; the problem is reported
infeasible"), and at a mid it becomes that mid's own record upward with
`proof=confirmed` -- the same rule one level up. Anything else resolves the
mid child's policy, which is `abort` (P2). Measured on
`d3-state-infeasible-mid`: HANG at 316 s before, `infeasible` exit 2 in 6 s
after, the mid's record and the root's routing in the same millisecond. A mid
never publishes an infeasible envelope, and a `claimed` proof never decides a
verdict.

### P7. Nested-decomposition forward compatibility

Under nested decomposition a "subproblem" may itself be an RMP with children, so
an `Abort` must be able to propagate UP a tree rather than only to a single
application. Tree propagation is **not implemented in this pass**. What must be
decided now, because deferring it is an IDL break, is the shape of `scope`.

**Decision: `scope` is a PATH, not a single origin.** Its grammar:

```
scope  ::= "overall" | "rmp" | subpath
subpath ::= "subproblem:" id ( "/" "subproblem:" id )*
```

A single-level origin is `subproblem:10048` -- byte-identical to what a flat
system produces, so nothing changes today. A nested origin two levels down is
`subproblem:10048/subproblem:10077`, read left to right from the root RMP. The
existing `pf_ResultsEnvelope::scope` (`pf_Results_Types.h:74`) already documents
`"subproblem:<id>"` and is a free string, so it accommodates the path without
change.

This is why `scope` is a `string` in the Task 4 IDL and not a struct or an
integer id: a nested origin is expressible without an IDL change later, which is
the whole point of spending five minutes on it now.

---

## 3. The per-outcome behavior matrix

Mechanism x policy -> action, envelope effect, machine transition. This is the
table the Task 0 unit tests are driven from, so a new policy value cannot be
added without a test.

| Mechanism (cause) | Policy | Action | Envelope effect | Machine transition |
|---|---|---|---|---|
| `ReplyTimeout` | `Substitute` | Block omitted from `blocksAnswered`; DIP prices it with CBC. Block marked round-skipped for the rest of the solve. | `pricing="mixed"`; `substitutedBlocks` += entry, `cause="reply_timeout"`, `roundSkipped=true` | `st_WAITING_SUBPROB_SOLUTION` -> `st_RUNNING_SOLVER` |
| `ReplyTimeout` | `Retry` | **Not retried** (P2 reconciliation: RELIABLE transport + stale-price guard). Logs `UnsupportedOperation` with the reason, falls through to `then`. | as `then` | as `then` |
| `ReplyTimeout` | `Abort` | Publish `PF_SERVICE_STATUS` `transport.timeout`; publish failure envelope; terminate the solve. | `status="Error"`; `serviceErrors` += entry; no objective asserted | `st_WAITING_SUBPROB_SOLUTION` -> `st_NONE` |
| `PeerLost` in a round (net4b, 19.D5: the awaited child's writer unmatched, or its lease expired, before the reply deadline; `transport.peer_lost scope=subproblem:<id>; host=<h>; phase=reply; transition=unmatched|not_alive`) | `Substitute` | As `ReplyTimeout`/`Substitute`, at the mark instead of the deadline (the lease is the bound). Round-skipped. | `pricing="mixed"`; `substitutedBlocks` += entry, `cause="reply_timeout"`; `degradedBlocks` reason `peer_lost` | as `ReplyTimeout` |
| `PeerLost` in a round | `Abort` | As `ReplyTimeout`/`Abort`; the entry's detail carries `peer_lost; transition=<t>; host=<h>`. | `status="Error"`; `serviceErrors` += entry | as `ReplyTimeout` |
| `PeerLost` at the barrier (net4b: `phase=readiness`, the readiness window still open) | built-in default / configured | As `ChildrenNotReady`: the wait ends at the mark, `state.children_ready ... reason=peer_lost`, `transport.children_not_ready ... reason=peer_lost; host=<h>`, Abort by the built-in default. | `degradedBlocks` reason `peer_lost` | as `ChildrenNotReady` |
| `PeerLost` in a RESOURCE round (net4e, NE-5; NB4-6's resource half: the awaited resource child's writer unmatched, or its lease expired, while its response was awaited; `transport.peer_lost scope=subproblem:<id>; host=<h>; phase=reply; round=<r>; block=<b>; lease_s=5; transition=unmatched|not_alive`, `PF_RESOURCE_PEER_LOST ... after <ms> ms.` on stdout) | `Abort` (a resource child's only policy) | As the resource `ReplyTimeout`: `event=no_solution ... cause=reply_timeout` with the detail `peer_lost; transition=<t>; host=<h>`, the same `ev_resource_response_timeout` and policy hook, at the mark instead of the deadline (`pf_ResponseTable::waitForChild`'s predicate, the price wait's shape). | `status="Error"`; `serviceErrors` += entry (`transport.timeout`, the detail `peer_lost; ...`) | as the resource `ReplyTimeout` |
| `WriteFailure` (>=1 other block published) | `Substitute` | Slot retired at once; block omitted; DIP prices it. Round-skipped. | `pricing="mixed"`; `cause="write_failure"` | `st_WAITING_SUBPROB_SOLUTION` -> `st_RUNNING_SOLVER` |
| `WriteFailure` (>=1 other block published) | `Retry` | Re-publish the same request at the same `iterCount` into the same armed slot, up to `n` times with `backoffMs`. On success the block rejoins `publishedBlocks`. | on success: nothing; on exhaustion: as `then` | re-arms, stays `st_WAITING_SUBPROB_SOLUTION`; on exhaustion as `then` |
| `WriteFailure` (>=1 other block published) | `Abort` | As `ReplyTimeout`/`Abort`, code `transport.write_failed`. | `status="Error"`; `serviceErrors` += entry | `st_WAITING_SUBPROB_SOLUTION` -> `st_NONE` |
| `WriteFailure` (zero blocks published, incl. every serial-path write failure) | any | **Row RMP-18 unchanged**: `emit_failed_to_publish_reduced_costs_and_reset`. The policy hook is unreachable from `st_SENDING_REDUCED_COSTS`; see P1's conflict. | `status="Error"` | `st_SENDING_REDUCED_COSTS` -> `st_NONE` |
| `ReportedFailure` (lost reply, or `PF_SERVICE_STATUS solver.invalid_result`; an empty reply is the origin, a point, since empty1) | `Substitute` | Block omitted; DIP prices it. Round-skipped. | `pricing="mixed"`; `cause="reported_failure"` | `st_WAITING_SUBPROB_SOLUTION` -> `st_RUNNING_SOLVER` |
| `ReportedFailure` | `Retry` | **Not retried** (the peer answered; the same question gets the same answer). Falls through to `then`. | as `then` | as `then` |
| `ReportedFailure` | `Abort` | Publish `PF_SERVICE_STATUS` `solver.invalid_result`; failure envelope; terminate. A MID child's entry (Abort is its default, P2) carries the mid's own cause in its detail; since mid1 (D10) a mid whose inner campaign ended with no feasible incumbent names `mid.no_incumbent` there, with the inner status, the iterations, the policy and its bound. | `status="Error"`; `serviceErrors` += entry | `st_WAITING_SUBPROB_SOLUTION` -> `st_NONE` |
| `Stopped` (notify2b, 19.B42: the child answered its request with `state.subproblem_stopped` -- an operator's `stop` reached it inside this campaign; price face only) | `Substitute` | Slot released by the record (retired as a pause's is); block omitted; DIP prices it; round-skipped for the rest of the inner campaign. **Never re-included**: nothing resumes a stop | `pricing="mixed"`; `cause="stopped"` (at a root through a mid's `SUBSTITUTED` answer as well); exit 11 | `st_WAITING_SUBPROB_SOLUTION` -> `st_RUNNING_SOLVER` |
| `Stopped` | `Retry` | **Not retried** (a stopped peer declines identically for as long as its campaign runs; `retryAppliesTo()` false). Falls through to `then` | as `then` | as `then` |
| `Stopped` | `Abort` (and a mid child's forced abort, B51) | At a ROOT whose every abort of the round is a stopped child's: the record goes on the wire (`state.command_rejected`), the entry leaves the envelope's `serviceErrors`, and the campaign ends `halted`, its diagnostics naming the stopped service, the block and the round; any other abort in the same round keeps `Error`. At a MID: its inner campaign ends as an abort does, its one failure record carrying `termination=stopped`, which its parent parks as `Stopped` | root: `status="halted"`; no `serviceErrors` entry; exit 12 | `st_WAITING_SUBPROB_SOLUTION` -> `st_NONE` |
| `ChildrenNotReady` (SEAM-1c: the child had not reported `state.module_adopted` when the readiness window closed; nothing was published to it) | built-in default | **Abort** (`pf_ApplyChildrenNotReadyDefault()`, source `children_not_ready_default`): a campaign whose children are not ready has no answer. Publish `PF_SERVICE_STATUS` `transport.children_not_ready` (scope `subproblem:<id>`, detail with the campaign and `window_seconds`); failure envelope; terminate | `status="Error"`; `serviceErrors` += entry; `degradedBlocks` reason `children_not_ready` | `st_WAITING_SUBPROB_SOLUTION` -> `st_NONE` (row 12 at the terminal event, B65's path) |
| `ChildrenNotReady` | configured `Substitute` / `Abort` | As the configured policy decides every other cause | as for `ReplyTimeout` | as for `ReplyTimeout` |
| `ChildrenNotReady` | `Retry` | **Not retried**: a re-publish would meet the child's previous watermark, the discard the barrier exists to prevent. Falls through to `then` | as `then` | as `then` |
| `WindowExhausted` (window1, W-4: the master's share of the application's results window -- window less elapsed since adoption, pauses excluded, less its margin -- had less than one whole second left when a wait for a child was due; no wait began) | any (forced; source `window_exhausted`) | **Abort**, whatever the child's policy: there is no one left to wait for. Recorded ONCE per campaign, and not at all when an outcome of the same round already aborts it (the campaign ends by that ONE named outcome; the master logs `state.reply_deadline ... outcome=window_exhausted_under_abort`). Publish `PF_SERVICE_STATUS` `transport.window_exhausted`, scope the MASTER itself (`overall`, or `subproblem:<mid id>`), origin the master, detail `window_seconds; elapsed_ms; margin_seconds; next_child_service_id`; failure envelope; terminate. Never a 1 s wait and never a `transport.timeout` per remaining child (SY-007) | `status="Error"`; `serviceErrors` += one entry `(transport.window_exhausted, <master scope>)` | `st_WAITING_SUBPROB_SOLUTION` -> `st_NONE` (the abort's row, at the terminal event) |
| `ServiceStopping` (waits1, W-1, SY-006: the service's stop flag -- SIGTERM/SIGINT -- ended a wait the campaign was parked in: a price reply, a rider attempt, the farm, a resource response or the readiness barrier; docs/design/dds_teardown.md s1a) | any (forced; source `service_stopping`) | **Abort**, whatever the child's policy: the service is leaving and nobody will wait for a re-ask. Recorded ONCE per campaign, and not at all when an outcome of the same round already aborts it (the master logs `state.reply_deadline ... outcome=service_stopping_under_abort`). Publish `PF_SERVICE_STATUS` `transport.service_stopping`, scope the MASTER itself, origin the master, detail `signal=stop_flag; wait=<which>; elapsed_ms; next_child_service_id`; the stopped wait's child is owed and released at the terminal; failure envelope best effort; the service then tears down. Never a `transport.timeout` (the child was not given its bound) | `status="Error"`; `serviceErrors` += one entry `(transport.service_stopping, <master scope>)` | `st_WAITING_SUBPROB_SOLUTION` -> `st_NONE` (the abort's row, at the terminal event) |
| `ChildLost` (waits1, W-3, SY-015: PROPOSED, **NOT LANDED**) | -- | Not built: a lost child's liveliness (`transport.liveliness_lost`) names no child -- the status carries a publication handle nothing maps to a service id -- and a child killed before its writer was asserted alive raises no event at all (docs/design/rider_timeouts.md s11.6, as corrected by waits1). A lost child's wait still runs to its bound and resolves as `ReplyTimeout` (or `ChildrenNotReady`) | -- | -- |
| (any cause) in a campaign the PARENT abandoned (window1, W-6: `cmd_ABANDON` arrived) | n/a | **Resolved silently**: no outcome is recorded, nothing is escalated or published, no envelope is sent. The abort flags the release set take the round head and the terminal event, exactly as an abort's do (the same rows; no new transition). The master records `campaign.abandoned` once and returns to idle through the existing halt-to-idle path | none (nobody is waiting) | as for `Abort` |
| `benders.negative_gap` (bend1, B-1, XX-002: a resource master's round has its upper bound BELOW its lower bound by more than the convergence tolerance -- the master's OWN invariant, not a child's failure) | none (not a policy outcome) | The campaign ends at that round; the one cause is the outcome's diagnostic, naming UB, LB, the gap, theta and theta's authored floor. Never `optimal` or `feasible`: the signed test that read it as converged is gone | `status="error"`; the cause in `diagnostics` and, since bend2 (C-5, bend1 Q1), ONE `serviceErrors` entry (scope `overall` at a root, category `solver`, the code and detail), so `pf_App` exits 9 | the terminal event of any `error` campaign (`ev_solver_failure`) |
| `benders.master_unproven` -- a resource master solve WITHOUT A PROOF (bend1, B-6, AO-005's LP arm: an LP or MIP master engine status Unknown / NotSolved) | none (not a policy outcome) | `MasterVerdict::Error` on both arms -- the LP arm took the objective of an unproven solve as a lower bound until bend1; the MIP arm has refused it since SP-F1. PrimalInfeasible and DualInfeasible keep their verdicts (`infeasible`, `unbounded`) | `status="error"`; diagnostic `engine=<name>; termination=<status>`; since bend2b (E-1, bend2 Q1, Q2) BOTH arms' also ONE `serviceErrors` entry with the master's own code `benders.master_unproven` (scope `overall` at a root, category `solver`, the diagnostic as detail), so `pf_App` exits 9. Until bend2b the LP arm named a child's `solver.invalid_result` (bend2, C-5) and the MIP arm's stayed the diagnostic alone (exit 7, SP-F1's) | as above |
| `benders.no_progress` (bend2, C-4, XX-011, B45; generalized by bend2b, E-3, bend2 Q4: a resource master's round in which NOTHING was installed -- no feasibility cut, no aggregate -- while a child did not answer feasibly; the next round would be the same round) | none (not a policy outcome) | The campaign ends at that round, never at the iteration cap: the one cause names the first such child, the round, what was measured and `reason=`: `no_certificate` (infeasible, no installable certificate: its violation as delivered and negated and the install threshold, or no certificate at all -- bend2's case), `rejected_cut` (its cut failed `pf_ValidateCut`), or `invalid_certificate` (its cut was marked `"certificate": false`: a materially wrong-signed ray, the rows named; never installed, bend2b E-2). A round that installed anything is progress; the cap keeps its meaning for those | `status="error"`; the cause in `diagnostics` and ONE `serviceErrors` entry (C-5), so `pf_App` exits 9 | as above |
| `benders.theta_floor_unproven` (bend2, C-6, XX-002's runtime half: at the first round in which every resource child answered, theta's floor as authored is above the sum of the children's reported provable floors, or that sum is -infinity under a finite floor) | none (not a policy outcome) | The campaign ends at that round (round 1 on every document in the tree) with the one cause naming the authored floor, the sum and each child's floor (and an unbounded child's column). A free theta proves; a child that reports no floor makes the sum unknown and ends nothing; a master whose epigraph costs nothing (a mid under a price parent) is skipped, as Z52 skips it | `status="error"`; the cause in `diagnostics` and ONE `serviceErrors` entry (C-5), so `pf_App` exits 9 | as above |
| `benders.root_epigraph_uncosted` (review1, V-7, XX-009: a resource ROOT master -- `pf_BendersConfig::isRoot`, filled from the RMP manager's mid identity -- whose objective gives its epigraph a coefficient of zero (or none), or a negative one) | none (not a policy outcome) | The campaign ends at round 1, BEFORE any master solve or allocation (a negative coefficient would first make the master unbounded): the one cause names the round, the coefficient (zero, or the negative value) and the repair `+ pf_theta`. The runtime twin of the reviewer's Z53, because `--deep` does not run at submission. A mid, and any caller that leaves `isRoot` false, keeps bend2's floor-check skip | `status="error"`; the cause in `diagnostics` and ONE `serviceErrors` entry (C-5), so `pf_App` exits 9 (bh2 notheta-ben: `optimal 2.0 agree=yes` until review1) | as above |
| `engine.master_relaxation` (review1b, W-4, XX-004: a resource master, root OR mid, whose LP arm's engine -- `clp` -- proved its RELAXATION optimal while an integer column of its model came back fractional beyond `kIntegralityTolerance` = 1e-6) | none (not a policy outcome) | `MasterVerdict::Relaxation`, handled where `Error` is: the campaign ends at that round with the one cause naming the round, the engine, the column and its value. Never `optimal`: the relaxation's objective bounds the problem and is not its answer. An INTEGRAL relaxation is the integer optimum and takes the `Optimal` verdict as before (the ladder's clp-master rows). A mid's campaign ends the same way (pf_BendersCertificate T3) | `status="error"`; the cause in `diagnostics` and ONE `serviceErrors` entry (C-5), so `pf_App` exits 9 (bh2 xx_d1_clp_master_relax: `optimal 37.999999999995275`, y2 = 0.5, until review1b) | as above |
| `solver.block_unbounded` (env1, E-2, XX-017's status half: a pricing child's engine PROVED its subproblem unbounded -- DualInfeasible: HiGHS kUnbounded, Clp's and Cbc's isProvenDualInfeasible(); the child's reply carries `termination=dual_infeasible`. Since eng1 HiGHS's kUnboundedOrInfeasible and Cbc's finished-but-empty search are probed (the relaxation, then a zero-objective MIP) and reach this terminal on MIP leaves when the block is proved unbounded; a probe that cannot decide stays `ReportedFailure` with `solver.unbounded_probe`) | none (not a policy outcome) | The block has a ray and no column, and no master carries rays until BND-D (ledger row 10). NOT parked, so no policy runs: the block is neither substituted nor handed to DIP's own CBC pricing (whose "CBC solver 2nd status" throw ended the campaign under the wrong cause). The master publishes ONE `PF_SERVICE_STATUS` record `solver.block_unbounded` (scope `subproblem:<id>`, detail `block=<n>; subproblem_service_id=<id>; rays=unsupported`) on the status channel, not into the envelope's `serviceErrors`; the round takes the accepted transition and the campaign stops at the named terminal (`pf_DecompApp::solveRelaxedAll()`, dipSolver()'s exception path). At a MID the cause is noted and the mid's one failure record carries it to the parent. | `status="Error"`, exit 7; the diagnostic names the block, the service and the engine; `pricing="distributed"`; no objective, bound or gap (`absent=...`); `proofStatus` `none`. `unbounded` when BND-D proves it | `st_WAITING_SUBPROB_SOLUTION` -> `st_RUNNING_SOLVER` (accepted), then `ev_solver_failure` -> `st_NONE` |
| A Benders loop's RETURNED failure (env1, E-7, RV-003: `installCut()`'s `data.lookup_failed` for a cut naming a column the master does not declare, or any failure `pf_BendersMaster::run()` returns) | none (not a policy outcome) | The cause travels with the outcome (the loop fills `causeCode` / `causeDetail` -- the column, the child, the round -- where it knows it; the manager fills them from `ran.error()` otherwise, and logs them) and reaches the envelope as the ONE loop-cause record beside the children's. It used to reach it as a bare Error. | `status="Error"`; `serviceErrors` += the loop cause, code and column named | as the loop's other terminals |

**A request or a column that cannot be built is an outcome like any other.** A
reduced-cost request that cannot be built or routed for a block
(`request_build_failed`, `block_mapping_inconsistent`) never left the master: it
is parked as a `WriteFailure`. A reply whose values cannot be built into a column
(`column_build_failed`: a non-zero value that names no column of the master, or
no objective to cost the column with) is an answer that cannot be used: it is
parked as a `ReportedFailure`, for a remote block and for a `placement.local`
one alike. Either way the block's own policy decides the round, by the rows
above; the round does not take the accepted transition around it. An EMPTY reply
is neither: it is an emptiness claim, and the claims' rules judge it
(`empty_reply`).

**Aggregation rule when one round produces several outcomes with different
policies:** `Abort` wins over `Retry` wins over `Substitute`. Rationale: a single
block whose configured policy says "an approximation here is not acceptable"
cannot be overruled by another block that is content to be approximated. The
losing blocks' outcomes are still recorded in provenance, so an `Abort` envelope
still names every block that failed in that round, not only the aborting one.

**CSV row RMP-18 annotation.** The fixture's notes column is amended to record
that the row describes the `Abort` policy's outcome and that under other
policies the write-failure path does not reach it. **Notes column only** -- no
machine, state, event or action name is altered, and the 1322-check test parses
this file and must pass unmodified.

---
| `SetupRefused` (env1b, B92: a CHILD master published a correlated `validation` status -- its own setup refusal -- before this master's first result; since eng1b also a LEAF, uncorrelated and matched by the `submission=<token>` at the end of its detail, and a refusal relayed after this master began pricing, published at its terminal) | n/a (no policy governs it) | **A rejection, not a missing reply**: the waits are released as W-6's abandon releases them, nothing more is asked of the child, and the SAME code is published at this node's own scope with `origin=<the child's scope>`; at a root that is the NACK | no envelope; the code in `serviceErrors`; `proofStatus: none`; exit 9 | as W-6's abandon: the campaign ends silently to idle |
| an unproven closing claim of a `best_effort` block (env1b, B94; built by eng1b) | n/a | the leaf stamps `best_effort` (a mid clean but for such claims replies it); the census counts it and the run continues; the campaign settles `feasible` with the incumbent. A policy-free block's unproven claim beside it still ends the run unsettled | `status="feasible"`, `bestBound`/`gap` `null`, `proofStatus: unproven`, `unsettled=<id>@<round>: best_effort` last in `diagnostics`; exit 10 | the ordinary terminal |

**The resource path's watermark honors the IDL's wraparound (net4e, NE-3;
bh2c s6 FI-7, B-008 -- B137).** `pf_ResourceAllocation_Listener::acceptIteration()`
discarded an allocation whose iteration count wrapped to the IDL's reset value
(`Discarded a stale resource allocation.` with `iterCount=1;
lastIter=4294967295`, measured at a32130e by `pf_InjectAllocation`), where
`pf_PriceWatermark::judge()` admitted it; and because a re-submitted
definition mints the same module ids, the poisoned watermark then discarded
the NEXT campaign's every allocation on that key (a 269 s wait and
`transport.timeout`, exit 9). Both watermarks now take the one spelling,
`pf_IterationWrapped()` in `pf_WatermarkWrap.h`: a count in the top sixteenth
of the range followed by one in the bottom sixteenth is the reset, never
stale; the listener says so (`phase=resource_allocation; ...
outcome=wrap_accepted`), and `pf_e2e_fi_resource_wrap` pins it.

## 4. Summary of conflicts with the running system

| # | Conflict | Evidence | Resolution |
|---|---|---|---|
| 1 | The frozen table has no route from `st_SENDING_REDUCED_COSTS` to the policy hook, so whole-round write failures cannot be policy-driven. | Fixture lines 18, 19, 26 | RMP-18 stands for that case; one new row recorded as a KB follow-up. Does not affect the multi-block case the scenarios exercise. |
| 2 | The batch path already diverges from the serial path on per-block write failure, undocumented (the serial path was deleted by seams2, S-1). | `pf_DecompApp.cpp:1382-1402` vs `:503-516` | Documented here (B3); the divergence is what makes P1 implementable, and the batch behavior becomes the specified one. |
| 3 | The brief's premise that `pf.problem_definition.v1` carries `PF_*` percent-encoded node attributes is not true of this tree. | `git grep PF_` over the builder, the input parser and the schema returns nothing | Attribute sited on `pf_ProblemServiceBindingSpec` instead, same granularity, additive, no version bump. |
| 4 | `Retry` is near-useless for the reply-timeout cause under RELIABLE transport. | Pass 1 stale-price guard + `RELIABLE_RELIABILITY_QOS` on both paths | `Retry` scoped to `WriteFailure`; the other causes fall through to `then` with a logged reason rather than silently burning timeouts. |
| 5 | `P4`'s "a fresh submission is accepted" cannot be exercised. | `App_Rmp_Service.cpp:486-488`, unconditional `break`, marked `TBD: Temporary` | `st_NONE` is reached and is correct; clean termination with the failure published is what is verified. Re-acceptance deferred to Pass 5, stated rather than implied. |
| 6 | `Fail` has no caller and no configuration path. | `setMissingSubproblemPolicy` has zero call sites | Removed in favor of `Abort` rather than aliased. |

**Memo verdict: PROCEED.** The stop-rule conditions are not met.

---

## TI-F -- WHAT THE POLICY DOES *NOT* GOVERN

The per-subproblem failure policy governs a missing COLUMN and nothing else: a
child that fails, pauses or falls silent while answering a CERTIFY RIDER is not a
missing-subproblem event, no policy value (`Substitute`, `Retry` or `Abort`) is
consulted for it, and at a candidate-terminal round it ends the run with
`solver.terminal_claim_unsettled` naming the claim and the cause.

The reason is the asymmetry `docs/design/rider_timeouts.md` s3 states: a missing
column costs an OPPORTUNITY and `Substitute` answers it honestly, because DIP can
price the block itself. A missing PROOF costs a PROOF, and DIP re-pricing the
block cannot certify a claim the run has already acted on in earlier rounds. The
same default that is correct for the first is catastrophic for the second -- it
would let an unproven claim ride out on an `Optimal` envelope, which is exactly
the outcome pass TI-D measured before the terminal-unsettled arm existed.
