# The Workbench & Engines campaign: the close

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

This is the campaign close. Track 1 ran W0 through W5 and closed in
[`workbench_close.md`](workbench_close.md); Track 2 ran E0 through E4 and closed
in [`engines_close.md`](engines_close.md); the two met across three merges, and a
supervised smoke station then ran three further engine passes -- E3b, E3c, E3d --
against a real cuOpt library on a real GPU.

This memo does not repeat either close. It states what the MERGED base does,
what it still refuses, what the campaign measured that neither track could have
measured alone, and what is honestly left. Every number in it was measured at
the merged base and is cited to the run that produced it.

**The one-line result.** Both gated GPU lanes are green for the first time in
the campaign, at this HEAD, on this machine: `cuopt-smoke` 16/16 and
`cuopt-roles-smoke` 13/13, with three engines agreeing on one relaxed instance.

---

## 1. WHAT EXECUTES

### 1.1 Track 1 -- the workbench

A resident `pf_Conductor` and a thin `pf` CLI speaking JSON Lines over an
AF_UNIX socket: twenty-two verbs, one protocol version, and an EMPTY
deferred-verb list. The catalog holds immutable, content-hashed, parent-linked
revisions with exact-ID, tag and full-text retrieval, and `pf spec validate`
takes its authority from `pf_App --dry-run` -- the real binary on a path that
creates no DDS participant -- rather than from the status the codec recorded at
ingest. Deployment is a side-effect-free plan (`pf_Conductor_DeployPlan`) and a
supervisor that OWNS the processes in dependency order, verifies pidfile
identity through `/proc` after `execv`, and observes three readiness kinds it
can genuinely see. Repeated execution is a pure decision engine
(`pf_Conductor_RunScheduler`: once / counted / continuous / interval, overlap
skip or queue, stop on consecutive failures or maxRuns, warm start carried or
cold) whose cadence grid is anchored at the campaign's ORIGIN so a cadence
cannot drift by each run's duration. The results plane and the log plane are
exec-based and document-granular; nothing is simulated that the run's own
documents do not carry. W5 added the prompt-pack compiler and, more importantly,
made the capability document unable to lie -- see section 5.

**The conductor deliberately holds no DDS participant.** `pf_Submit_Flow::run()`
ends every path with a process-global one-way `TheServiceParticipant->shutdown()`,
and W3's probe measured the second half of the reason: the InfoRepo endpoint is
pinned at the first factory call for process life, so a resident
participant-holding daemon could not serve per-deployment InfoRepos at all. The
conductor therefore EXECS the staged `pf_App`.

### 1.2 Track 2 -- the engines

`solver.engine` is honored per BINDING rather than per process, at a price
subproblem, a resource subproblem and a resource master, with an absent binding
resolving the role default. HiGHS is linked and dispatched at three roles, and
its duals and Farkas ray were measured against Clp's on a non-degenerate 3x3
with strict complementarity asserted before its adapter was written. Benders
feasibility cuts are built from a TRANSPORTED ray and optimality cuts from
TRANSPORTED duals. `solver.guarantee` executes: an uncertified round that would
close the pricing loop is referred to an exact engine first, the referral is
DECIDED rather than unconditional (the control child certifies zero times under
the same guarantee in the same campaign), and a ray-incapable engine at a
resource child is refused at validation by CAPABILITY rather than by name. cuOpt
is a dlopen-loaded, probe-gated adapter with no build-time dependency anywhere in
the tree -- no `find_package`, no include directory, no linked library, no
vendored source.

### 1.3 The supervised smoke station -- E3b, E3c, E3d

This is the part neither close memo could write, because it needed hardware.

**E3b measured the mis-target.** The reading going in was that the gated lanes
were pointing an LP-only engine at pfe001's `binary` columns, so E3b relaxed the
staged COPIES to a pure LP -- same matrix, same RHS, same 0/1 bounds, an EMPTY
`INTORG`/`INTEND` section, with the committed fixture proved byte-identical to
HEAD on every run. **The relaxation changed nothing**, and that measurement was
the finding: the price dispatch site called `solveMip()` UNCONDITIONALLY and
stamped the literal `price_subproblem_mip`, and neither consulted the model.
`clp` -- no GPU, no probe, no cuOpt code on its path -- failed IDENTICALLY on the
identical instance while `highs` solved it to 6.0, which isolated the defect away
from cuOpt entirely and showed that clp had been latently broken at LP pricing
since E2, unreachable only because every prior fixture was integral. E3b left
both lanes' `role=price_subproblem_lp` checks written and RED rather than
softening them to match the defect.

**E3c gave the dispatch the model.** One site now reads the integrality of the
price container it already holds -- `m_OsiSymph.getNumIntegers()`, the model this
round loaded and re-stamped, never a re-parsed file -- and branches: integers
present reaches `solveMip()` and stamps the unchanged literal; zero integers
reaches `solveLp()` and stamps the new `price_subproblem_lp`. The fix names no
engine; it asks the model a question about itself. The MIP arm is the identical
call with the identical arguments stamping the identical literal, so every
inherited lane is byte-stable across the change BY CONSTRUCTION.

**E3d gave the adapters locality, and symphony its LP.** E3c's LP arm made two
adapter defects reachable. `pf_Engine_Clp::solveLp` read status off the CALLER's
container, which at a price child is an `OsiSymSolverInterface` whose
`isProvenDualInfeasible()` is an unconditional `throw CoinError` -- an honest
refusal had become a process abort. `pf_Engine_Symphony` declared `caps().lp =
true` with no `solveLp()` behind it, so the base class refused every LP the
certifier asked for. Both were fixed in the adapters, and what closed them is a
standing rule:

> **THE LOCALITY RULE.** An engine determines status, solution and duals from
> ITS OWN solved instance ONLY -- never from the caller's container. The
> caller's model may be READ for data before a solve begins; it may never be
> ASKED what a solve concluded.

Symphony's `caps().lp` was made TRUE IN FACT rather than retracted -- `caps()` is
byte-unchanged and there is now an implementation behind its `lp` bit -- which is
the ratchet's own discipline applied to a capability claim.

**THE THREE OBJECTIVES, on one relaxed instance, all present for the first
time:**

```
  objectives -- cuopt='5.999999999998' highs='6.0' clp='6.0'
```

pfe001's own hand oracle is 6.0, and the relaxed instance was proved by hand
algebra to attain 6.0 at an integral vertex, so the relaxation did not move the
problem. The clp leg's pricing diagnostics on that instance run
`objective = 0, 4, 0, 6` -- the same sequence as the highs leg's, round for
round, not merely the same final number.

---

## 2. WHAT REFUSES -- the reconciled inventory

Three files hold the campaign's refusal inventory, and a fourth and fifth pin
the semantic rules that are document errors rather than withheld capabilities.
Every entry below was asserted GREEN by running its suite at the merged base:
`pf_RefusalInventory_Tests` **30 checks**, `pf_RefusalInventory_Workbench_Tests`
**46 checks**, `pf_RefusalInventory_Engines_Tests` **33 checks**, all with zero
failures, plus `pf_ProblemInput_Adversarial_Tests` and
`tests/promptpack/EXPECTED.tsv` through the REAL validator.

**KIND is the load-bearing column.** The four kinds are not interchangeable:
SOUNDNESS rules never retire; CAPABILITY refusals do not move with the machine;
AVAILABILITY refusals do, and only those; LEGALITY is decided before either.

### 2.1 The capability-expansion inventory -- `tests/unit/pf_RefusalInventory_Tests.cpp`

| # | Refusal | Test | Kind | Retiring / landed | Roadmap |
|---|---|---|---|---|---|
| 1 | resource-over-price mid | `inventoryResourceOverPriceMid` | pinned (NOTE) | not scheduled | `mixed_composition.md` s7; needs entry 11 first |
| 2 | `lagrangian` binding | `inventoryUnexecutedBindings` | pinned (NOTE) | not scheduled | capability_expansion_close.md s4 |
| 3 | `primal_subgradient` binding | `inventoryUnexecutedBindings` | pinned (NOTE) | not scheduled | capability_expansion_close.md s4 |
| 4 | integer resource recourse | `inventoryIntegerRecourse` | **semantic / soundness** | **never retires** | none -- Benders cuts come from LP duality and integer recourse provides none |
| 5 | Substitute on a resource child | `inventorySubstituteOnResourceChild` | **semantic / soundness** | **never retires** | none -- there is no surrogate for a CUT |
| 6 | engine `highs` | `inventoryEnginesAndKinds` | **retired** | **LANDED at E2** -- lanes `pfe001`, `pfe004h`, `pfe-mixed` | done |
| 7 | engine `cuopt` | `inventoryEnginesAndKinds` | **conditional** | **CONVERTED at E3**; both branches pinned | availability -- moves with the machine |
| 8 | `kind: gpu` | `inventoryEnginesAndKinds` | **conditional** | **CONVERTED at E3**; both branches pinned | availability -- moves with the machine |
| 9 | hybrid downward mixing | `inventoryHybridDownwardMixing` | pinned (REFUSAL) | not scheduled | capability_expansion_close.md s4 |
| 10 | `returnScopes` naming a non-master | `inventoryReturnScopeNonMaster` | **semantic** | **never retires** | none |
| 11 | price-over-resource mid, nonzero `pf_theta` | `inventoryRecourseCostPromotion` | pinned (REFUSAL) | not scheduled | recourse-cost promotion; PREREQUISITE for entry 1 |
| 12 | nested-RESOURCE tree | `inventoryNestedResourceTree` | pinned (NOTE) | not scheduled | nothing relays an allocation through an intermediate resource node |

**Entries 7 and 8 cite BOTH branches, which is the whole point of a
CONDITIONAL.** The suite pins the refusing branch (`probe FAILING`: the note
fires, the graph is incompatible, and the note NAMES the probe outcome
`lib_missing`) AND the accepting branch (`probe OK, via the stub`: no note, the
graph is COMPATIBLE, `pf_Submit_Flow` accepts). One alone is worth nothing -- a
conditional asserted only on its refusing branch is satisfied by a probe
hard-wired to false, which looks identical to a correct implementation on every
machine that lacks the hardware. Both branches are driven by the suite's own
stub and force-flag, so these five and four checks are MACHINE-INDEPENDENT and
stayed green when the real library arrived.

### 2.2 The workbench inventory -- `tests/unit/pf_RefusalInventory_Workbench_Tests.cpp`

| # | Refusal | Test | Kind | Retired at | Executing lane |
|---|---|---|---|---|---|
| W1 | `placement.spawn` | `inventorySpawnPlacement` | **retired** | W3 | `wb-spawn` |
| W2 | `placement.auto` | `inventoryAutoPlacement` | **retired** | W3 | `wb-auto` |
| W3 | `runSpec.mode: counted` | `inventoryRunSpecModes` | **retired** | W4 | `wb-repeat` |
| W4 | `runSpec.mode: continuous` | `inventoryRunSpecModes` | **retired** | W4 | `wb-continuous` |
| W5 | `runSpec.mode: interval` | `inventoryRunSpecModes` | **retired** | W4 | `wb-repeat` |
| W6 | `observability` differing from the defaults | `inventoryObservability` | **retired** | W4 | `wb-logs` |
| P1-P4 | the four POSITIVE controls | `controlBaseIsValid`, `inventoryRunSpecModes`, `inventoryObservability`, `controlCatalogIsNeverRefused` | controls | n/a | they are what make the six above mean something |

**All six workbench ratchet rows are retired, and every one was FLIPPED rather
than deleted**, so each retirement is proved rather than merely no longer
contradicted. The file's count fell 49 -> 46 while its coverage GREW: seven
four-check refusal cases became seven one-check accepted cases, and six new pins
arrived -- `cron` and `event_triggered` as schema-invalid, count and interval
applicability in both directions, and the `logs.display` enum survivor.

### 2.3 The engines inventory -- `tests/unit/pf_RefusalInventory_Engines_Tests.cpp`

| # | Refusal | Test | Kind | Retiring / landed | Roadmap |
|---|---|---|---|---|---|
| E1 | `solver.guarantee` present | `inventorySolverGuarantee` | **retired** | **LANDED at E4** -- lanes `pfe-certify`, `pfe-fallback` | done |
| E2 | cuopt in a MIP-requiring position | `inventoryCuOptMipBeta` | **CAPABILITY** | **ADDED at E3; NEVER retires on hardware** | `options.allowBeta`, gated behind an adapter test that proves the integer path -- and if it lands, E2 is FLIPPED, never deleted |

**E2's never-retires rationale, stated because it is the campaign's sharpest
distinction.** Entries 7 and 8 move with the machine: installing cuOpt and
plugging in a GPU makes a cuopt document executable. E2 does not: **installing
hardware does not give the adapter a MIP.** Hardware must never widen a
capability claim, so E2 lives here as a REFUSAL rather than there as a
CONDITIONAL. Its five checks include the control that proves the distinction is
real -- cuopt at a `resourceMaster` is refused with the probe FORCED unavailable
AND **still** refused with a WORKING library.

Beside E1, four SEMANTIC rulings that survive its retirement and are asserted on
their own merits for the first time now that the ratchet no longer covers them:

| Refusal | Code | Kind | Never retires because |
|---|---|---|---|
| `action: fallback` with no engine | `solver.guarantee_fallback_engine_required` | semantic | a fallback with no engine is an incomplete document, not a withheld capability |
| a role-illegal fallback engine | `solver.guarantee_fallback_engine_role_incompatible` | semantic | decided through the SAME role table `solver.engine_role_incompatible` uses -- reused, not restated |
| a requirement outside `{exact_required, best_effort}` | codec | semantic | a vocabulary error |
| an action outside `{fallback, refuse}` | codec | semantic | a vocabulary error |

And the two E4 CAPABILITY refusals, which are also document errors rather than
ratchet entries and are therefore **not scheduled to retire**:

| Refusal | Code | Kind | Never retires because |
|---|---|---|---|
| a ray-incapable engine at a resource child with no ray-capable fallback | `solver.guarantee_ray_capability_required` | **capability** | a Benders cut needs a certificate; an engine that cannot produce one cannot be made to by any machine. Retiring it means a new ray-capable ENGINE, which widens what may be bound -- it does not retire the rule |
| a named fallback engine that is itself ray-incapable | `solver.guarantee_fallback_ray_incapable` | **capability** | the same, one level down. Two codes rather than one because they fail for different reasons and the author needs the diagnostic that says which |

Both messages NAME `dualRays`, and the ordering control is asserted directly: a
guarantee naming cuopt as a recourse fallback passes the ROLE table cleanly and
is refused ANYWAY, with the lane asserting that the ROLE code did NOT fire.

### 2.4 Pinned outside the three inventories -- no orphans

Every refusal named in either close memo has a pin. These are the ones that live
elsewhere, recorded here so the inventory has no orphan and no invented row:

| Refusal | Code | Pinned by |
|---|---|---|
| `placement.auto` with an empty list | `placement.auto_empty` | `pf_ProblemInput_Adversarial_Tests.cpp` |
| an `auto` alternative that is itself `auto` | `placement.auto_nested` | the same, and `tests/promptpack/EXPECTED.tsv` (a03, code AND pointer) |
| `count` / `intervalSeconds` applicability, all four directions | `run_spec.count_required`, `count_not_applicable`, `interval_required`, `interval_not_applicable` | `pf_ProblemInput_Adversarial_Tests.cpp` and `pf_RefusalInventory_Workbench_Tests.cpp`; `count_required` also `EXPECTED.tsv` (a04) |
| `applicationId` is not a stable ID | `catalog.application_id` | `pf_ProblemInput_Adversarial_Tests.cpp` |
| `ownerNodeId` outside its boundary | `coupling.owner_outside_boundary` | `tests/promptpack/EXPECTED.tsv` (a06, code AND pointer) |
| a non-dip engine at a `priceMaster` | `solver.engine_role_incompatible` | `pf_ProblemInput_Adversarial_Tests.cpp`, `pf_EngineHighs_Parity_Tests`, and `pf_RefusalInventory_Tests.cpp` |
| cuopt at either master role | `solver.engine_role_incompatible` | `pf_EngineCuOpt_Loader_Tests.cpp`, `pf_RefusalInventory_Engines_Tests.cpp`, lane `pfe-cuopt-refusal` branch 2 |
| Osi **ranged** (`R`) and **free** (`N`) rows under cuopt | by name, at the adapter | `pf_Engine_CuOpt.cpp:167-168` -- refused, never approximated. This one is stated in code and has no inventory entry; it is a translation refusal inside an adapter rather than a document-level rule |

---

## 3. THE cuOpt POSTURE

**cuOpt is probe-gated, and the probe is the only thing that decides.** There is
no build-time dependency on cuOpt anywhere in this tree and there is not intended
to be. The adapter is compiled in on every machine; the library and the device it
needs may be on none of them; and a run-time probe with four ordered outcomes
(`lib_missing`, `symbol_mismatch`, `no_gpu`, `ok`) is what answers. The symbol
check runs BEFORE the device check, pinned by a stub that exports
`cudaGetDeviceCount` and omits a required symbol. **Role legality is decided
BEFORE availability**, proved by an illegal role refused with a WORKING library
and a control showing the stub reported `ok` on that run.

**It is now hardware-verified, on host A's RTX 5090.** The supervised smoke
station of 2026-08-13/14 installed a real `libcuopt-cu13` 26.8.0, and at this
HEAD both gated lanes are fully green: `cuopt-smoke` **16/16** and
`cuopt-roles-smoke` **13/13**, three record runs of each, verdict-identical, 17s
and 6s. The declaration subset -- hand-derived from documentation across E3 and
never checked against a shipping library -- was verified against the real install
for the first time: no name we declare is missing from the installed header, and
none is missing from the export table of 60 exported `cuOpt` names. The
certification machinery engaged on its own merits, with no test hook: cuopt
answers `caps().proofStatuses` FALSE, so all four of its rounds were referred to
symphony, symphony performed four certifying solves, and symphony never appeared
in the candidate role.

**The install recipe is in [`engine_cuopt.md`](engine_cuopt.md) s7.1, and it was
corrected at this close against what was actually executed.** The wheel is
`libcuopt-cu13` from NVIDIA's own index, not `nvidia-cuopt-cu12` from plain PyPI,
which does not resolve at all. s3's Group B paragraph carries the second measured
correction: this wheel links cudart STATICALLY with the symbol hidden, so the
handle-then-`RTLD_DEFAULT` resolution the probe performs needs cudart made
ambient, and the remedy is an LD_PRELOAD in the environment rather than a change
to the code. **The no-own-`dlopen` principle stands.** What the measurement
narrows is the reading of one outcome: a `no_gpu` answer can mean "cudart is not
loadable in-process", not only "there is no device".

**Host B remains the portable-demo item.** `engine_cuopt.md` s7 is written as
the host B procedure and host B is still where a portable demonstration would
run; host A is the machine that has the GPU and is where the verification
actually happened. Nothing about the lanes needs to change to run them there --
the gate is `PF_E2E_CUOPT=1` plus a real install, and the procedure is the one
s7.1 now documents.

---

## 4. WHAT IS HONESTLY REMAINING

Nothing in this table is a defect being reported as a feature. Each row says what
is not there and what it would take.

| # | Item | Statement |
|---|---|---|
| 1 | **Per-run correlation ids** (W4-F1) | A campaign's runs share ONE correlation id, because `makeCorrelationId`'s sequence is per process and every run execs fresh. The cid is a REVISION identity; run identity is `runId`. The results plane's dedupe key was widened to `(run_id, correlation_id, node_id, seq)` to survive it, and `assert_wb_repeat.sh` asserts the collision as a MEASURED FACT so a future minting change fails the lane. Lives in `pf_Submit_Flow.cpp`, which no W pass owned. **Supervised post-campaign.** |
| 2 | **The cuOpt dual-sign `'L'`-row hypothesis** | **UNMEASURED.** The `'L'`-row negation in `pf_Engine_CuOpt::solveLp` is a hypothesis carried in code and it says so at the site. No lane consumes cuopt duals -- pricing consumes `objective` and `primal` only -- so even a green gated lane does not exercise the orientation. E1 measured HiGHS's orientation before writing its adapter; the cuopt passes could not, and did not pretend to. **Roadmap: a cuopt entry in the math-gate 2x2** (`pf_EngineHighs_MathGate_Tests`, against `benders_cut_algebra.md`). |
| 3 | **Capability-driven refusal at dry-run** (finding F2) | An engine whose `caps().mip` is `false`, bound to a price child whose model genuinely IS integral, still refuses at SOLVE time rather than at validation. E3c made the CONTINUOUS case work; this makes the INTEGRAL case refuse early. The two were never alternatives. `engine_seam.md` s8.5, extended from `dualRays` to `mip` through the `pf_EngineCapabilityFacts.h` pattern. |
| 4 | **Symphony's LP path transports no duals** | DECLARED, not overlooked. `OsiSymSolverInterface::getRowPrice()` and `getReducedCost()` ask SYMPHONY for nothing: each allocates an array on first call, `memset`s it to ZERO and returns it (`OsiSymSolverInterface.cpp:1269-1290`). Filling the transport from them would publish zeros as multipliers -- the invented evidence `hasDuals` exists to prevent. `caps().duals` and `caps().reducedCosts` stay FALSE for symphony and were already truthful. |
| 5 | **The probe step-4b design question** | An explicit-`PF_CUOPT_LIB`-scoped cudart companion load, which would turn a misleading `no_gpu` into `ok` with no operator action. NOT built: it changes the probe's state machine, needs its own stub coverage for absent and wrong-ABI companions, and the question of whether an explicit `PF_CUOPT_LIB` licenses a second `dlopen` should be decided in the open. **The no-own-`dlopen` principle stands. Supervised revisit.** |
| 6 | **`results.follow` is batched, not live** | `pf_Conductor::answer()` returns a string, composing a verb's events and its reply into ONE write. The content and the order are exact; only ARRIVAL is batched. A callback-based writer fixes it and is a protocol-path change wanting its own pass. |
| 7 | **One deployment per conductor / one master pool** | This build stages exactly ONE RMP directory, so a NESTED topology cannot be spawned. It is why `wb-repeat`, `wb-continuous` and `wb-results` run against the harness's constellation rather than one they started. |
| 8 | **`cron` and `event_triggered` are schema-invalid** | Deliberately NOT in the `runSpec.mode` enum, so they are refused as `schema.enum` rather than accepted and ignored. Absent from the vocabulary is a stronger guarantee than present and refused. Adding them means a real trigger source, not an enum entry. |
| 9 | **The cuOpt MIP beta: `options.allowBeta` is unimplemented** | Inventory entry E2. If it lands it must be gated behind an adapter test that proves the integer path -- never on the strength of the beta's existence -- and E2 is FLIPPED, never deleted. |
| 10 | **Restart policies: none** | The scheduler stops on consecutive failures; it does not RESTART a failed SERVICE. That is the supervisor's half and needs a health signal the supervisor can act on. |
| 11 | **Retention: none** | `pf_result_event` grows without bound and nothing prunes it. `logs.persist: false` is a WARNING about the run directory's lifetime, not a deletion this build performs, and the lane asserts the warning rather than a deletion. |
| 12 | **Remote deploy providers** | The control plane is AF_UNIX and local by construction. A remote transport needs AUTHENTICATION first: `pf_ProblemInput_README.md` is explicit that a SHA-256 digest does not authenticate who produced a document. |

---

## 5. THE CAMPAIGN TALLY

### 5.1 Passes and merges

| | |
|---|---|
| Track 1 (Workbench) | **W0, W1, W2, W3, W4, W5** -- six passes, closed by `workbench_close.md` |
| Track 2 (Engines) | **E0, E1, E2, E3, E4** -- five passes, closed by `engines_close.md` |
| The supervised smoke station | **E3b, E3c, E3d** -- three further engine passes against real hardware (E3c required two attempts: a RED gate report, then the pass) |
| Merges | **WE merge 1** (contracts + engine seam), **WE merge 2** (catalog/conductor + engine runtime), **WE merge 3** (campaign integration) and its **reconciliation** |

### 5.2 Retirements and conversions -- the ratchet at close

| Entry | State | Pass | Proved by |
|---|---|---|---|
| W1 `placement.spawn` | **RETIRED** | W3 | lane `wb-spawn` |
| W2 `placement.auto` | **RETIRED** | W3 | lane `wb-auto` |
| W3 `runSpec.mode: counted` | **RETIRED** | W4 | lane `wb-repeat` |
| W4 `runSpec.mode: continuous` | **RETIRED** | W4 | lane `wb-continuous` |
| W5 `runSpec.mode: interval` | **RETIRED** | W4 | lane `wb-repeat` |
| W6 `observability` non-default | **RETIRED** | W4 | lane `wb-logs` |
| 6 -- engine `highs` | **RETIRED** | E2 | lanes `pfe001`, `pfe004h`, `pfe-mixed` |
| E1 -- `solver.guarantee` | **RETIRED** | E4 | lanes `pfe-certify`, `pfe-fallback` |
| 7 -- engine `cuopt` | **CONDITIONAL**, both branches pinned | E3 | `pfe-cuopt-refusal`, `pfe-cuopt-stub`, and now `cuopt-smoke` on real hardware |
| 8 -- `kind: gpu` | **CONDITIONAL**, both branches pinned | E3 | the same |
| E2 -- cuopt MIP-beta | **ADDED**, unconditional, not scheduled to retire | E3 | `inventoryCuOptMipBeta`, including the working-library control |

**Eight retirements, two conversions, one addition. Every retirement was
executed as a FLIP of the pinning test rather than a deletion**, so each is
proved rather than merely no longer contradicted -- and each flip left the
SEMANTIC rules beside it standing, asserted for the first time on their own
merits now that the ratchet no longer covers them. **W5 retires nothing,
deliberately**: a pass that ships a document cannot earn a retirement, and a
retirement claimed by prose is the thing this ratchet exists to prevent.

### 5.3 Findings

| Finding | Pass | What it was | State |
|---|---|---|---|
| **W4-F1** | W4 | a campaign's runs share ONE correlation id | OPEN, bounded, asserted as a measured fact; section 4 row 1 |
| **TW-F1** | W3 | the control socket path budget -- `sockaddr_un.sun_path` is 108 bytes and a workdir-relative socket makes the path depend on checkout depth | CLOSED: the socket lives OUTSIDE the workdir and an over-long directory is refused at staging with the byte count |
| **F2** | E3b | a price subproblem was dispatched as a MIP UNCONDITIONALLY; the dispatch site consulted neither the model nor the engine | CLOSED for the continuous case at E3c; the integral case is section 4 row 3 |
| **F3a** | E3c / E3d | `pf_Engine_Clp::solveLp` read status off the CALLER's container, reaching a vendor predicate that is an unconditional `throw` -- an honest refusal had become a process abort | CLOSED at E3d by the LOCALITY RULE |
| **F3b** | E3c / E3d | `pf_Engine_Symphony` declared `caps().lp = true` with no implementation behind it | CLOSED at E3d by making the claim TRUE, not by retracting it |
| the E4 certifier defect | E4 | `setColSolution()` into the price container installs a SYMPHONY incumbent computed against the WRONG objective vector, and the poisoned cut-off survives a model reload | CLOSED by `OsiSymSolverInterface::reset()`; the latent hazard for any future site running two engines over one price container in one round is a standing follow-up |
| the W2 capability drift | found at W5 | the hand-kept engine list said `highs` was refused for a whole merge after E2 retired it, and BOTH pinning sites went on passing | CLOSED at W5 by sourcing the document from the two runtime surfaces that decide it |

**The drift is the campaign's sharpest lesson and is worth restating.** Nothing
failed. Two copies of one stale sentence agree with each other indefinitely, and
the only thing that would ever have caught it was a human reading two files side
by side. W5 removed the POSSIBILITY rather than the instance, and the same guard
caught the next instance on its first cross-track merge -- which is exactly its
purpose.

---

## 6. CARRIED FORWARD UNCHANGED: what is owed upstream (Ted / COIN-OR)

Both items stand exactly as `capability_expansion_close.md` section 3 wrote
them. Nothing in this campaign touched either, and nothing in it changes what
they ask for.

**6.1 The `solveRelaxedAll` memo.** `docs/design/dip_batch_pricing_memo.md`
stands as written. The batch-pricing path publishes every block's request before
waiting on any reply, which is what makes concurrent distributed pricing possible
at all; DIP's own `solveRelaxed()` contract is one block at a time. The memo
records the reading of the vendored source that justified the override and the
measurement that confirmed the overlap.

**6.2 The `DecompApp` ownership question.** A `pf_DecompApp` cannot be deleted
once DIP has built an algorithm over it: `~DecompApp` frees `m_objective`,
`m_modelR` and `m_modelC` while `DecompAlgoPC` has already released some of
those, and the process aborts with a measured double free. So a retired app is
ABANDONED rather than deleted. At a ROOT that costs one abandoned app per
submission; **at a MID it costs one per PRICING EVENT**, because a mid
initializes a fresh app for every reduced-cost vector its parent sends. The
question for upstream is whether `DecompApp` can be given a documented ownership
contract -- either it owns its model members or the algorithm does -- so that a
long-running service can retire an app rather than leak it. Untangling it
downstream means changing DIP's ownership, which this campaign's rules put out of
bounds.

---

## 7. KNOWLEDGE-BASE FOLLOW-UPS, consolidated

Four, from both tracks. Each would mislead a reader who found it first.

1. **The prompt stack is SUPERSEDED.** The Rf_KB's host A `.ini` problem paths,
   raw-SQL registry queries, generated C++, and the instruction "you must not ask
   follow-up questions" describe a system this runtime no longer is. **None of it
   was imported into `promptpack/`**, and it should not be imported later. Mark
   the pages superseded and point them at `docs/design/prompt_pack.md`; do not
   delete them, because they are the record of what the system was. The
   replacement for each is a mapping rather than a deletion --
   `pf.problem_definition.v1` for the `.ini` paths, `placement.query` resolved
   against the registry for the raw SQL, nothing at all for the generated C++
   (the pack produces documents and the runtime is already built), and the
   clarification policy for the no-questions rule.
2. **The NSS binary catalog needs two additions**, with the fields the existing
   entries carry: **`pf`** (the CLI -- parses a word path into one verb plus
   arguments, autostarts a conductor if none answers, prints; no DDS) and
   **`pf_Conductor`** (the resident daemon -- catalog handle, deployment
   supervisor, run scheduler, results plane, log router; single instance via a
   lock with stale detection; **holds no DDS participant**). Both are built by
   the `we/w` CMake block and are absent from every `PF_PROBLEM_INPUT_ONLY`
   configure.
3. **The superseded cuOpt YAML manifest.** It describes a BUILD-TIME integration
   with an install prefix. There is no build-time dependency on cuOpt anywhere in
   this tree and there is not intended to be. Anyone provisioning from that
   manifest would prepare a machine for an integration that does not exist.
4. **The cuOpt strategy documents' RMP-only framing.** They place cuOpt at the
   restricted master problem. The role table refuses cuopt at BOTH master roles:
   at a `resourceMaster` because `caps().mip` is false, and at a `priceMaster`
   because dip is pinned there and no dispatch site exists. **cuopt is a
   SUBPROBLEM engine in this runtime**, and the strategy documents should say so.

---

## 8. THE ROADMAP, consolidated

Ordered by what each unblocks. Track-1 items keep the numbering
`workbench_close.md` s6 gave them; Track-2 items keep `engines_close.md` s6's.

### 8.1 Engines

1. **Measure the cuOpt dual orientation** against `benders_cut_algebra.md`'s 2x2,
   as E1 did for HiGHS. A cuopt entry in `pf_EngineHighs_MathGate_Tests` is the
   right shape. Until it exists the `'L'`-row negation stays a labeled
   hypothesis at three sites. **This is now the top engines item**, because the
   supervised smoke that used to head this list has been done.
2. **Capability-driven refusal, generally** (`engine_seam.md` s8.5). Done once,
   for `dualRays`. Three of cuopt's refusals -- resourceMaster, MIP, and recourse
   -- are all derivable from `caps()` rather than restated by name, and
   `pf_EngineCapabilityFacts.h` is the shape the general version takes.
3. **A caps/implementation agreement test**: assert that every registered
   engine's `caps().lp` / `caps().mip` agrees with whether the corresponding verb
   is overridden. It would have caught F3b at E2 and will catch the next one.
4. **Move the LOCALITY RULE into `engine_runtime.md` s2/s3**, where the container
   rules live, citing `engines_close.md` s4.1 for the measurement that produced
   it.
5. **`solvesCallerModel()` as a per-CALL question.** Today it is a per-engine
   constant, and clp is now an engine whose honest answer differs by arm.
6. **Decide, with a measurement, whether clp's foreign arm should transport duals
   and reduced costs.** It solves an interface it owns, so they are genuinely
   available there -- but the orientation must be measured against
   `pf_BendersCuts`' convention before anything is filled, exactly as E1 did.
7. **OSI-under-DIP**, then **a native column-generation master**, so a price
   master becomes a dispatch site like the other three.
8. **`options.allowBeta` for the cuOpt MIP**, gated behind an adapter test that
   proves the integer path.
9. **Dual rays from more engines**; **the routing adapter**; **remote / gRPC
   mode**; **multi-GPU**; **SYMPHONY warm start**.
10. **The timing-free assertion basis** (E0 follow-up 4, restated by every pass
    since). Eight consecutive passes have now paid the normalization cost.

### 8.2 Workbench

The sixteen-row ledger in `workbench_close.md` s6 stands unchanged. Its highest
items: **per-run correlation ids** (W4-F1, and the single highest-value one), **a
background campaign** (which unblocks `campaign status` in flight, overlap
against a genuinely running run, and a live `--follow` at once), **a live event
writer**, **a second staged master directory** (without which a nested topology
cannot be spawned), **restart policies**, **retention**, and **a TUI** over the
same twenty-two verbs.

### 8.3 Composition

From `capability_expansion_close.md` s4, unchanged: **multi-cut Benders**,
**recourse-cost promotion** (inventory entry 11, and a PREREQUISITE for entry 1),
**resource-over-price composition** (entry 1), **nested-resource trees** (entry
12), **Benders cut-pool warm start at a mid**, **a pause against a live resource
master**, and **`--command` / `--update` against a resource constellation**.

---

## 9. CITATIONS

Everything asserted above is in one of these. The two close memos are normative
for their own tracks; this memo is normative only for the merged base.

| Source | What it carries |
|---|---|
| [`workbench_close.md`](workbench_close.md) | Track 1's close: what the workbench executes, its six retirements, the W5 drift, the Rf_KB mapping, the sixteen-row roadmap |
| [`engines_close.md`](engines_close.md) | Track 2's close: what executes with the lane that proves it, **what is NOT proven**, the refusal table with its four kinds, and s4.1 -- finding F2 with its E3c and E3d amendments and the LOCALITY RULE |
| `~/pf_run_reports/w_pass0..w_pass5_*.md` | the six Track-1 pass reports |
| `~/pf_run_reports/e_pass0..e_pass4_*.md` | the five Track-2 pass reports |
| `~/pf_run_reports/e_pass3b_*.md`, `e_pass3c_*.md` (two), `e_pass3d_*.md` | the smoke station's three passes; `e_pass3c_20260814T033142Z.md` is the RED gate report that preceded the pass |
| `~/pf_run_reports/cuopt_smoke_20260813.txt` | the smoke station's own transcript -- the GPU sanity check, the wheel install, the declaration verification, the cudart diagnosis, and the gated lanes |
| [`engine_cuopt.md`](engine_cuopt.md) | the adapter, the probe state machine, the declaration subset and its verification procedure, and the install recipe corrected at this close |
| [`engine_seam.md`](engine_seam.md), [`engine_runtime.md`](engine_runtime.md), [`engine_highs.md`](engine_highs.md), [`engine_roles_guarantees.md`](engine_roles_guarantees.md) | the seam contract, the container rules, the HiGHS measurement, the role/guarantee tables |
| [`we_campaign_schema.md`](we_campaign_schema.md) | the schema ratchet ledger and the retirement schedule, stamped FINAL at this close |
| [`capability_expansion_close.md`](capability_expansion_close.md) | the previous campaign's close, including what is owed upstream (section 6 here) |

**A NOTE ON THE SMOKE ARCHIVE'S CHRONOLOGY, because it matters to anyone citing
it.** `cuopt_smoke_20260813.txt` is a running transcript and it is NOT
chronologically clean. It contains an earlier `CLOSE-1` section that reports
`assert_cuopt_smoke: 9 passed, 7 failed` while naming this same HEAD
(`e95b53b`), followed by a `TREE_CLEAN` line and a `CUOPT_SMOKE_COMPLETE`
marker. **That section is SUPERSEDED and its completion marker is false**: it ran
against binaries built before the E3d adapter fixes, which is the stale-binary
lesson that made the A3 build mandatory in every pass since. The citable evidence
is the FINAL section that follows it -- `16 passed, 0 failed` and
`13 check(s)` / `ASSERT PASS`, the three objectives
`cuopt='5.999999999998' highs='6.0' clp='6.0'`, ending at the archive's true last
line, `GATED_PAIR_GREEN`. The earlier section is left in place rather than
deleted, because a transcript that has been tidied is no longer a transcript.
