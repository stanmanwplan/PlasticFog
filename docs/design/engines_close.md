# Track 2 close: the engines campaign

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The closing memo for the Workbench & Engines campaign's ENGINES track. Five
passes: E0 built the seam, E1 built and proved HiGHS, E2 landed per-binding
dispatch, E3 landed cuopt behind a run-time probe, E4 made `solver.guarantee`
execute.

**Read section 2 before reading anything else as a claim about correctness.**
A substantial part of the cuOpt work is proven against stubs that do no
mathematics, and what those stubs can and cannot establish is the most important
thing in this memo.

Companion memos: [`engine_seam.md`](engine_seam.md),
[`engine_highs.md`](engine_highs.md), [`engine_runtime.md`](engine_runtime.md),
[`engine_cuopt.md`](engine_cuopt.md),
[`engine_roles_guarantees.md`](engine_roles_guarantees.md).

---

## 1. WHAT EXECUTES

Every row below names the lane or test that proves it. A row with no proof is
not in this table.

### 1.1 Engine selection (E1, E2)

| Capability | Proven by |
|---|---|
| `solver.engine` honored at a **price subproblem** | `pfe001` -- oracle 6.0, both children on highs, zero symphony solves |
| `solver.engine` honored at a **resource subproblem** | `pfe004h` -- oracle 40.0, both robots on highs, zero clp solves |
| `solver.engine` honored at a **resource master** | `pfe004h` -- integral master on highs, zero cbc solves |
| Dispatch is **per binding**, not per process | `pfe-mixed` -- one campaign, sub1 symphony=2/highs=0, sub2 symphony=0/highs=2 |
| An absent binding resolves the **role default** | `pfe-mixed` control; and the whole inherited matrix, byte-stable |
| Benders **feasibility** cuts from a TRANSPORTED ray | `pfe004h` -- 2 feasibility cuts installed |
| Benders **optimality** cuts from TRANSPORTED duals | `pfe004h` -- 1 aggregate optimality cut, gap closed |
| HiGHS reaches the SAME optimum as Clp/Cbc | `pfe004h` against pf004b's own oracle, READ from `assert_resource.sh` |
| HiGHS duals and Farkas ray match Clp's | `pf_EngineHighs_MathGate`, `pf_EngineHighs_Parity` -- a non-degenerate 3x3 with strict complementarity asserted |

### 1.2 cuOpt availability (E3)

| Capability | Proven by |
|---|---|
| The probe reaches **all four** outcomes, **in order** | `pf_EngineCuOpt_Loader` -- 77 checks; the symbol check runs before the device check, pinned by a stub that exports `cudaGetDeviceCount` and omits a required symbol |
| `engine cuopt` / `kind gpu` are **CONDITIONAL**, both branches | `pfe-cuopt-refusal` (refusing), `pfe-cuopt-stub` (accepting), and both branches in the inventory units |
| Role legality is decided **before** availability | `pfe-cuopt-refusal` branch 2 -- an illegal role with a WORKING library, refused anyway, with a control proving the stub reported `ok` on that run |
| The E-side and codec-side executability answers AGREE | one function, `pf_CuOptProbe.h`, asserted equal in both probe states |

### 1.3 Guarantees (E4)

| Capability | Proven by |
|---|---|
| A guarantee block is **ACCEPTED** and executed | `pfe-certify` -- app exit 0 where the same document exited 4 before the flip |
| An uncertified round that would close the pricing loop is **CERTIFIED** by an exact engine first | `pfe-certify` -- 2 referrals `highs -> symphony`, and symphony really solved |
| Certification is **DECIDED**, not unconditional | `pfe-certify` control -- the OTHER child, same engine, same guarantee, **ZERO** certifications |
| Certification does not move the answer | `pfe-certify` -- objective 6.0, pfe001's own oracle, READ from `assert_pfe001.sh` |
| A ray-incapable engine at a resource child is **REFUSED at validation** | `pfe-fallback` negative half, and `pf_RefusalInventory_Engines` |
| ROLE-LEGAL but CAPABILITY-REFUSED | `pfe-fallback` negative half asserts the ROLE code did NOT fire; unit case (c) |
| An infeasible recourse under a ray-incapable engine is answered by the **fallback**, tagged with its source engine | `pfe-fallback` -- 6 `cuopt -> clp` records, 6 clp re-solves at the fallback role |
| The fallback produces real cuts and the real answer | `pfe-fallback` -- 2 feasibility + 1 optimality cut, objective 40.0 (pf004b's oracle) |
| `perNode` engine / terminationStatus / proofStatus are **populated** | `pfe-certify` -- root `dip` / `optimal` / `proved` |
| UNPROVEN never survives to a declared-optimal root | `pfe-certify`, asserted as its own check |
| `dualRays` has ONE definition, shared by codec and engines | `pf_SolverEngine_Tests` -- asserted over every name the registry lists |

---

## 2. WHAT IS **NOT** PROVEN

Stated plainly, because a closing memo is the easiest place for a capability
claim to appear by accident.

* **NO cuOpt LIBRARY HAS EVER BEEN LOADED BY THIS CAMPAIGN.** Both gated lanes
  have never run. Consequently:
  * `pf_cuopt_c_decls.h` is **unverified** against NVIDIA's shipping
    `cuopt_c.h`. The declarations are hand-derived from documentation, and the
    stubs were written from the *same* subset -- so stub-and-adapter agreement is
    internal consistency and nothing more.
  * **The adapter's arithmetic is unproven.** No number cuOpt would produce has
    ever been checked against anything.
  * **cuOpt's dual sign convention has never been measured.** The `'L'`-row
    negation in `pf_Engine_CuOpt::solveLp` is a HYPOTHESIS carried in code, and
    it says so at the site. E1 measured HiGHS's orientation before writing its
    adapter; the cuopt passes could not, and did not pretend to.
* **`--lane pfe-fallback` proves nothing about cuOpt's mathematics either.** The
  stub's entire contribution is the word INFEASIBLE, which hands the round to
  clp; every number the lane checks is clp's. What it proves is the REFERRAL and
  the TAG, which is exactly what it claims.
* **The child's "no improving column" test is a conservative
  over-approximation** of DIP's acceptance test, measured and recorded in
  [`engine_roles_guarantees.md`](engine_roles_guarantees.md) s5.3. It can only be
  wrong by certifying too much.
* **A node's `proofStatus` is a statement about that node's own solve**, never
  about its children's. There is no field on the wire for a child's
  certification to travel in; `Messenger.idl` is frozen for every live struct (the legacy HEADLIGHT_MODULE and NODES_MODULE were removed by DEAD-2).
* **At a master, `proved` and "status is Optimal" are structurally tied**, so the
  "unproven never survives" assertion is a REGRESSION GUARD rather than an
  independent discovery.

---

## 3. WHAT REFUSES, AND THE TEST THAT PINS IT

| Refusal | Code | Kind | Pinned by |
|---|---|---|---|
| A non-dip engine at a `priceMaster` | `solver.engine_role_incompatible` | legality | `pf_ProblemInput_Adversarial_Tests`, `pf_EngineHighs_Parity_Tests` |
| cuopt at either master role | `solver.engine_role_incompatible` | legality | `pf_EngineCuOpt_Loader_Tests`, `pfe-cuopt-refusal` branch 2 |
| cuopt in a MIP-requiring position | (inventory E2) | **capability** | `pf_RefusalInventory_Engines_Tests` -- and deliberately NOT probe-wired |
| cuopt / `kind: gpu` when the probe fails | note, probe-gated | **availability** | `pf_RefusalInventory_Tests` entries 7, 8 -- CONDITIONAL, both branches |
| A ray-incapable engine at a resource child with no ray-capable fallback | `solver.guarantee_ray_capability_required` | **capability** | `pf_RefusalInventory_Engines_Tests`, `assert_pfe_fallback.sh` |
| A named fallback engine that is itself ray-incapable | `solver.guarantee_fallback_ray_incapable` | **capability** | the same two -- including the ROLE-LEGAL case |
| `action: fallback` with no engine | `solver.guarantee_fallback_engine_required` | semantic | `pf_RefusalInventory_Engines_Tests` |
| A role-illegal fallback engine | `solver.guarantee_fallback_engine_role_incompatible` | semantic | the same, through the SAME role table |
| A requirement outside `{exact_required, best_effort}` | codec | semantic | `pf_RefusalInventory_Engines_Tests` (E4) |
| An action outside `{fallback, refuse}` | codec | semantic | the same |
| Integer recourse at a resource child | `problem.integer_resource_recourse` | **soundness** | never retires |
| Substitute on a resource child | policy | **soundness** | never retires -- there is no surrogate for a CUT |
| Osi ranged/free rows under cuopt | by name | capability | refused, never approximated |

**The four kinds are not interchangeable.** Soundness rules never retire.
Capability refusals do not move with the machine. Availability refusals do, and
only those. Legality is decided before either.

---

## 4. GATED, AWAITING THE SUPERVISED SMOKE

**Host A carries an RTX 5090 and has no cuOpt installed.** `nvidia-smi` reports
the device; the library is not there. Both gated lanes print `SKIPPED (gated)`
and exit 0, and `PF_E2E_CUOPT` has never been set by any pass in this campaign.

| Lane | Asks |
|---|---|
| `cuopt-smoke` (E3) | Does cuopt compute the right number at a price subproblem? Parity with highs to 1e-4 AND pfe001's own hand oracle of 6.0 -- parity alone would be satisfied by two engines wrong in the same direction |
| `cuopt-roles-smoke` (E4) | Does cuopt work as a CANDIDATE engine? With **no** test hook set: cuopt answers `caps().proofStatuses` FALSE, so its rounds are uncertified on their own merits and every one must be referred to symphony |

**The procedure is a supervised session before M1**, per
[`engine_cuopt.md`](engine_cuopt.md) s7: install the wheel, point `PF_CUOPT_LIB`
at the real library, confirm `--lane pfe-cuopt-stub` still passes, then run each
gated lane. **Do the declaration diff FIRST** (s3.1) -- `nm -D` against the real
export table matters more than the header diff, because the probe resolves
against the export table.

Expected first failure, and it is not a defect: `symbol_mismatch:<name>`. The
adapter is arranged so a wrong name in the hand-derived subset degrades to a
NAMED refusal rather than to a crash or a wrong answer, and
`assert_cuopt_roles_smoke.sh` calls it a **declaration defect** rather than a
machine problem so the reader fixes the right file.

### 4.1 FINDING F2 -- a price subproblem is dispatched as a MIP unconditionally

**Added by E pass 3b, from the first real-GPU execution of both gated lanes.**
Supersedes nothing; the expectation above was not wrong, it was incomplete.

**What was expected.** The supervised smoke of 2026-08-13 measured both gated
lanes stalling with `status=not_solved`, and the reading at the time was that
the lanes were pointing an LP-only engine at pfe001's `binary` interface
columns -- i.e. that the fault was **model-derived integrality at a
cuopt-bound position**, which passes validation because the MIP-beta refusal is
a *document-level* rule and there is no document-level statement of integrality
to refuse. The fix that follows from that reading is to relax the models.

**What was measured.** Pass 3b relaxed them -- `stage_relaxed_pfe001()` in
`run_engines.sh`, applied to staged COPIES, with the committed fixture proved
byte-identical to `HEAD` on every run and the staged models proved to carry no
`binary`/`integer` declaration. The compiled MPS confirms it: same matrix, same
RHS, same 0/1 bounds, and an **empty** `INTORG`/`INTEND` section. On that
instance, with a real `libcuopt-cu13` 26.8.0 on an RTX 5090:

| Leg (one staged instance, three engines) | `caps().mip` | Stamp | Objective |
|---|---|---|---|
| `highs` | **true** | `engine=highs; role=price_subproblem_mip; status=optimal` (x4) | **6.0** |
| `clp` | false | `engine=clp; role=price_subproblem_mip; ms=0.003143; status=not_solved` | none, app exit 3 |
| `cuopt` | false | `engine=cuopt; role=price_subproblem_mip; ms=0.005632; status=not_solved` | none, app exit timeout |

**The relaxation changed nothing.** The cuopt stamps are the same stamps the
2026-08-13 session recorded against the integral model. So integrality was
never the cause.

**The cause.** `pf_SubprobService_Solver_Manager.cpp:510` calls
`solveEngine->solveMip()` at a price subproblem **unconditionally**, and
line 511 stamps the literal `price_subproblem_mip`. Neither consults the model.
There is no LP branch at that site -- `solveLp()` is reached only from the
*resource* paths (lines 3189, 3264). An engine whose `caps().mip` is false
therefore refuses at a price child **whatever the model contains**, and the
refusal arrives as an `ev_solver_failure` rather than as an answer.

**`clp` is the control that isolates it.** clp has no GPU, no probe, no
`PF_CUOPT_LIB` and no cuOpt code on its path, and it fails identically on the
identical instance. The common factor is `caps().mip == false`; the engine that
differs is the engine that has it true. This is not a cuOpt defect.

**And it is reachable from a document that validates.** `clp` and `cuopt` are
both **role-legal at `priceSubproblem`** in the role table, so a document
binding either one at a price child passes validation and then cannot execute.
That is the gap: **role legality is checked, capability is not.**

**Consequences observed downstream, both measured:**

* `cuopt-smoke` -- the child's refusal produces no reply, the failure policy
  has nothing to act on, and the campaign **stalls to its timeout**.
* `cuopt-roles-smoke` -- **zero** certification records. The guarantee
  machinery never engages, because a solver *refusal* is not an *uncertified
  round*; only the second is referred to an exact engine. The one thing this
  lane exists to observe is downstream of a solve that never happened.

**The durable fix, and it is not in the lanes.**
[`engine_seam.md`](engine_seam.md) s8.5 -- capability-driven refusal at
validation. The rule already exists in prose and already has one instance
(`dualRays`, pass 4) and one shared-function pattern
(`pf_EngineCapabilityFacts.h`). Extended to `mip`, a price-subproblem binding
naming an engine with `caps().mip == false` is refused **at dry-run**, by
capability rather than by name, and the failure moves from a stalled campaign
to a named refusal before any DDS entity exists. The alternative -- branching
the dispatch site on the model's integrality so a continuous block reaches
`solveLp()` -- is a larger and more interesting change, and it is the one that
would make an LP-only engine genuinely *usable* at a price child rather than
merely *refused politely*. **Both are supervised post-campaign items; neither
is in E pass 3b's ownership, which is lanes only.**

**What the lanes now do about it.** Both gated assert scripts check
`role=price_subproblem_lp` and both **fail** on it today. The checks are
written to the contract the relaxation establishes, not to the behavior
measured -- a check rewritten to match today's behavior would go green and
would then be the reason nobody fixed this.

**AMENDED BY E PASS 3c (2026-08-14) -- THE ROOT CAUSE IS THE DISPATCH SITE,
AND IT IS NOW FIXED THERE.** Pass 3b's diagnosis above is correct and is left
standing exactly as it was written; what it left open was which of the two
remedies it named would be taken. It is the second.
`pf_SubprobService_Solver_Manager.cpp` now reads the integrality of the price
container it already holds -- `m_OsiSymph.getNumIntegers()`, the model this
round loaded and re-stamped, never a re-parsed file -- and branches on it:
integers present reaches `solveMip()` and stamps the unchanged literal
`price_subproblem_mip`; zero integers reaches `solveLp()` and stamps the new
literal `price_subproblem_lp`. Both gated lanes' `role=price_subproblem_lp`
checks -- written red by pass 3b and never softened -- are green on that
branch, and the latent `clp` defect pass 3b isolated as its control is fixed by
the same line. The fix names no engine: it asks the model a question about
itself. The MIP arm is the identical call with the identical arguments stamping
the identical literal, which is why every inherited lane is byte-stable across
the change **by construction** rather than by hope.

**What this does NOT do, stated so it is not read as done.** An engine whose
`caps().mip` is `false`, bound to a price child whose model genuinely IS
integral, still refuses at solve time and still refuses as the honest
`status=not_solved` this section describes -- the stall class stays exactly
where pass 3b put it. The document-level remedy for that case --
capability-driven refusal at dry-run, [`engine_seam.md`](engine_seam.md) s8.5
extended from `dualRays` to `mip` through the `pf_EngineCapabilityFacts.h`
pattern -- remains on the roadmap and remains supervised post-campaign work.
The two were never alternatives to each other: this one makes an LP-only engine
*usable* where the model permits it, and s8.5 makes it *refused early* where
the model does not.

**AMENDED BY E PASS 3d (2026-08-14) -- F3a AND F3b ARE CLOSED, AND WHAT CLOSED
THEM IS A STANDING RULE.** Everything above is left exactly as pass 3b and pass
3c wrote it. Pass 3c's LP arm made two adapter defects reachable and measured
them; this pass fixes both, in the two adapters, and **both gated lanes are now
fully green** -- `cuopt-smoke` 14/2 -> **16/0** and `cuopt-roles-smoke` 11/2 ->
**13/0**, three record runs of each, verdict-identical, 17s and 6s. The
three-way parity check has three numbers in it for the first time: cuopt
`5.999999999998`, highs `6.0`, **clp `6.0`**.

> ### THE LOCALITY RULE (standing, from this pass on)
>
> **An engine determines status, solution and duals from ITS OWN solved
> instance ONLY -- never from the caller's container.** The caller's model may
> be READ for data before a solve begins; it may never be ASKED what a solve
> concluded. An engine that is not the container's kind establishes its own
> instance (`pf_Engine_Highs`, `pf_Engine_CuOpt`, and now `pf_Engine_Clp` on a
> foreign container); an engine that IS the container's kind establishes that
> fact with a checked `dynamic_cast` and solves in place
> (`pf_Engine_Cbc`, `pf_Engine_Symphony`, and `pf_Engine_Clp` at its two
> inventoried Clp sites).
>
> The rule is not new policy -- it is the clause the E2 copy-and-return
> contract always implied and never wrote down. A container's status vocabulary
> belongs to its own subtype, and a subtype is entitled to refuse:
> `OsiSymSolverInterface::isProvenDualInfeasible()` is an unconditional
> `throw CoinError` (`OsiSymSolverInterface.hpp:182-185`). An unguarded status
> query is therefore not a style question but a live abort.

**F3a -- `pf_Engine_Clp::solveLp` read status off the caller's container.**
Under the LP price dispatch that container is an `OsiSymSolverInterface`, the
throwing predicate above was reached, nothing caught it, and the child
TERMINATED: `terminate called after throwing an instance of 'CoinError'`, zero
engine stamps, app exit 3. An honest refusal had become a process abort. The fix
recovers the engine's own kind by `dynamic_cast`; the two inventoried Clp sites
take that arm and are byte-unchanged, and a container of another kind is READ
(the same read set `pf_Engine_Highs` already uses on this container), copied
into a fresh `OsiClpSolverInterface`, solved there, and read there. The answer
is published back with `setColSolution()` -- the one write, determining nothing
-- because `solvesCallerModel()` is TRUE for clp and R14's ratchet is to make a
claim true rather than retire it. **Measured after the fix:** four
`engine=clp; role=price_subproblem_lp; status=optimal` stamps, app exit 0,
`clp_objective` 6.0, and a pricing diagnostic sequence
(`objective=0, 4, 0, 6`) identical to the highs leg's on the same instance.

**F3b -- `pf_Engine_Symphony` declared `caps().lp = true` with no `solveLp()`.**
The base class refused every LP the engine was asked for
(`engine=symphony; role=price_subproblem_lp; status=not_solved`), so the
certifier could not certify a continuous price subproblem and the certification
solve failed. The capability claim was the *honest half* of that defect --
SYMPHONY does solve a continuous instance -- so the claim was made TRUE rather
than retracted: `caps()` is byte-unchanged and there is now an implementation
behind its `lp` bit. It solves the caller's container in place because that
container is this engine's own kind (established by the same checked
`dynamic_cast` `solveMip()` uses), because the seam's rule is that the engine
holds nothing, and because the freshness the certifier needs is already applied
by the caller (a fresh interface, `m_OsiSymph = OsiSymSolverInterface()`, the E4 precedent). `initialSolve()` is
`freeCachedResults(); sym_solve(env_);` -- the same vendor call
`branchAndBound()` makes, which on a model with no integrality *is* an LP solve.
**Measured after the fix:** four
`engine=symphony; role=price_subproblem_lp; status=optimal` stamps, each
followed by `outcome=certified_no_improving_column`, against four referrals from
cuopt, with symphony never in the candidate role.

**No duals from symphony, and that is measured rather than cautious.**
`OsiSymSolverInterface::getRowPrice()` and `getReducedCost()` ask SYMPHONY for
nothing: each allocates an array on first call, memsets it to ZERO and returns
it (`OsiSymSolverInterface.cpp:1269-1290`). Filling the transport from them
would publish zeros as multipliers -- the invented evidence `hasDuals` exists to
prevent. `caps().duals` and `caps().reducedCosts` stay FALSE for symphony and
were already truthful.

**One sentence of pass 3c's amendment is corrected here rather than rewritten
above.** It says "the latent `clp` defect pass 3b isolated as its control is
fixed by the same line". The dispatch half was; the adapter half was F3a, which
that pass discovered only after writing the sentence. **The clp defect is closed
by TWO changes, in two passes: the dispatch branch (3c) and the locality fix
(3d).** Pass 3c's text is left standing, as its own paragraph asks.

**What this still does NOT do.** An engine whose `caps().mip` is `false` bound
to a genuinely INTEGRAL price child still refuses at solve time -- the stall
class stays exactly where pass 3b put it, and
[`engine_seam.md`](engine_seam.md) s8.5 is still its remedy. And
`solvesCallerModel()` remains a per-engine constant: clp answers TRUE and keeps
that answer true on the copy arm by publishing, which works but is a per-call
question answered per engine. Declaring a per-call override would touch
`pf_Engine_Clp.h`, outside this pass's ownership, and is recorded as a
follow-up.

---

## 5. KNOWLEDGE-BASE FOLLOW-UPS

Both are stale relative to what the tree now does, and both would mislead a
reader who found them first.

1. **The superseded cuOpt YAML manifest.** It describes a build-time integration
   with an install prefix. There is no build-time dependency on cuOpt anywhere in
   this tree -- no `find_package`, no include directory, no linked library, no
   vendored source -- and there is not intended to be. Anyone provisioning from
   that manifest would prepare a machine for an integration that does not exist.
2. **The cuOpt strategy documents' RMP-only framing.** They place cuOpt at the
   restricted master problem. The role table refuses cuopt at BOTH master roles:
   at a `resourceMaster` because `caps().mip` is false, and at a `priceMaster`
   because dip is pinned there and no dispatch site exists. cuopt is a
   SUBPROBLEM engine in this runtime, and the strategy documents should say so.

---

## 6. ROADMAP

Ordered by what each one unblocks, not by size.

1. **The supervised cuOpt smoke.** Everything in section 2's first bullet turns
   on it. This machine has the GPU; it needs the library. Nothing else on this
   list should be started first.
2. **Measure the cuOpt dual orientation** against
   [`benders_cut_algebra.md`](benders_cut_algebra.md)'s 2x2, as E1 did for HiGHS.
   A cuopt entry in `pf_EngineHighs_MathGate_Tests` is the right shape. Until it
   exists the `'L'`-row negation stays a labeled hypothesis at three sites.
3. **OSI-under-DIP.** DIP selects its own IP solver through `DecompIPSolver` and
   the binding's `solver.engine` cannot reach it, which is why `priceMaster`
   refuses every engine but dip. Reaching it would make the price master a
   dispatch site like the other three.
4. **A native column-generation master**, so a price master is an engine question
   rather than a coordinator question at all. The larger version of item 3.
5. **The routing adapter.** cuOpt's routing solver is a different problem class
   with a different interface and no seam site today.
6. **`options.allowBeta` for the cuOpt MIP**, gated behind an adapter test that
   proves the integer path -- never on the strength of the beta's existence. If
   it lands, inventory entry E2 is FLIPPED, never deleted.
7. **Dual rays from more engines.** `dualRays` is true for clp and highs only.
   Every additional ray-capable engine widens what a resource child may bind to
   without a fallback, and each one needs its own math-gate measurement.
8. **Remote / gRPC mode.** cuOpt ships a self-hosted server; this adapter is
   in-process only.
9. **Multi-GPU.** The probe answers "is there a device", not "how many" and not
   "which". A multi-device placement is a placement question as much as an engine
   one.
10. **SYMPHONY warm start.** Of this registry's engines only clp reports
    `warmStartPrimal`/`warmStartDual` true, and the resource master consumes it
    -- pf_BendersMaster passes the flag every round after the first and
    pf_Engine_Clp::solveLp honors it. cuopt's optional PDLP setters are
    reported too and nothing consumes those. Honoring one on symphony would
    mean holding solver state across rounds and forfeiting the fresh-instance
    rule -- a design decision, not a member. E4's certification defect
    (section 5.4 of [`engine_roles_guarantees.md`](engine_roles_guarantees.md))
    is a preview of what that state costs when it is not deliberate.
11. **Capability-driven refusal, generally** ([`engine_seam.md`](engine_seam.md)
    s8.5). Pass 4 did this once, for `dualRays`. Three of cuopt's refusals --
    resourceMaster, MIP, and now recourse -- are all derivable from `caps()`
    rather than restated by name, and the shared-function pattern in
    `pf_EngineCapabilityFacts.h` is the shape the general version takes.
12. **The timing-free assertion basis** (E0 follow-up 4, restated by every pass
    since). Five consecutive passes have now paid the normalization cost.

---

## 7. THE RATCHET, AT CLOSE

| Entry | State | Pass |
|---|---|---|
| 6 -- engine `highs` | **RETIRED** | E2 |
| 7 -- engine `cuopt` | **CONDITIONAL**, both branches pinned | E3 |
| 8 -- `kind: gpu` | **CONDITIONAL**, both branches pinned | E3 |
| E2 -- cuopt MIP-beta | **ADDED**, unconditional, not scheduled to retire | E3 |
| E1 -- `solver.guarantee` | **RETIRED** | E4 |

Every engines-side entry the campaign scheduled has reached its terminal state.
Each retirement was executed as a FLIP of the pinning test rather than a
deletion, so the retirement is PROVED rather than merely no longer contradicted
-- and each flip left the SEMANTIC rules beside it standing, asserted for the
first time on their own merits now that the ratchet no longer covers them.
