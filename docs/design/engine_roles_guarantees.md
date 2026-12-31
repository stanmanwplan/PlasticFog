# Engine roles and guarantees: the decision table

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

E-track pass 4. E0 built the seam, E1 built and proved HiGHS, E2 made the
binding's `solver.engine` actually decide who solves, E3 added cuopt behind a
run-time probe. This pass makes `solver.guarantee` EXECUTE, and this memo is the
one place the three questions a binding raises are answered together:

1. **Is this engine LEGAL here?** -- the role table (E2/E3).
2. **Can this build RUN it at all?** -- executability, which for cuopt is a
   property of the machine (E3).
3. **Can it produce what this role's answer REQUIRES?** -- capability, which is
   what pass 4 adds.

The three are asked in that order and they are deliberately not collapsed.

Companion memos: [`engine_seam.md`](engine_seam.md) (the interface),
[`engine_runtime.md`](engine_runtime.md) (dispatch, the container rule, F2),
[`engine_cuopt.md`](engine_cuopt.md) (the probe and what it does not prove),
[`workbench_contract.md`](workbench_contract.md) (the guarantee's shape).

---

## 1. THE THREE VOCABULARIES, AND WHY THEY MUST NOT MERGE

E3 introduced CONDITIONAL as a third kind of inventory entry and stated the rule
this memo inherits:

> **Capability is not availability.** Installing cuOpt and plugging in a GPU
> makes a cuopt document executable. It does not give the adapter a MIP, and it
> does not give it a dual ray.

Pass 4 makes that rule load-bearing rather than a caution, because it now has
three refusals that would be wrong if merged:

| Question | Decided by | Moves with the machine? |
|---|---|---|
| LEGALITY | `pf_ProblemInput::solverEngineAllowedForRole()` | **no** -- never consults the probe |
| AVAILABILITY | `pf_CuOptProbe::available()` | **YES** -- one function, codec and engine alike |
| CAPABILITY | `pf_EngineCapabilityFacts.h`, `pf_EngineCaps` | **no** -- a hardware change must never widen a capability claim |

A GPU box and a CI box must give the SAME legality verdict and the SAME
capability verdict on a document that is wrong on both, and may differ only on
availability. That is why `solverEngineAllowedForRole()` does not consult the
probe, and why the cuopt MIP-beta refusal (inventory entry E2) is deliberately
NOT probe-wired.

### 1.1 The single-source rule, applied twice

E3 established it for availability: the E-side answer and the codec-side answer
must be **literally one function**, because two constants that agree today drift
tomorrow and drift SILENTLY.

Pass 4 applies the same rule to the one capability a codec-side refusal reads.
`pf_EngineCapabilityFacts.h::pf_EngineNameSupportsDualRays()` is not a copy of
the caps table -- **it is where every `pf_Engine_*::caps()` in this tree gets its
own `dualRays` bit from.** `pf_SolverEngine_Tests` asserts the agreement over
every name the registry lists, so an engine added later that hardcodes its bit
fails a test rather than creating a second opinion.

---

## 2. THE ROLE x ENGINE TABLE (unchanged by this pass)

| Role | dip | symphony | clp | cbc | highs | cuopt | custom |
|---|---|---|---|---|---|---|---|
| `priceMaster` | **LEGAL** | refused | refused | refused | refused | refused | unconstrained |
| `priceSubproblem` | refused | **LEGAL** | **LEGAL** | **LEGAL** | **LEGAL** | **LEGAL** | unconstrained |
| `resourceMaster` | refused | refused | **LEGAL** | **LEGAL** | **LEGAL** | refused | unconstrained |
| `resourceSubproblem` | refused (a) | refused (a) | **LEGAL** | refused (a) | **LEGAL** | LEGAL (b) | unconstrained |

(a) `problem.integer_resource_recourse` -- a resource subproblem's model must be
continuous, because Benders cuts are derived from LP duality and integer
recourse does not provide it. A soundness rule, not a capability one; it never
retires.

(b) Legal, and **refused by the capability rule of section 4** unless the
binding's guarantee names a ray-capable fallback. This is the row that makes the
legality/capability distinction operational rather than philosophical.

`Custom` remains the sole unconstrained name, still guarded by its own
executability refusal: it names no adapter, so there is nothing to probe for and
nothing to dispatch to.

---

## 3. THE CAPABILITY MATRIX AS BUILT

| Capability | clp | cbc | symphony | highs | cuopt |
|---|---|---|---|---|---|
| `lp` | yes | **no** | yes | yes | yes |
| `mip` | no | yes | yes | yes | **no** |
| `duals` | yes | no | no | yes | yes |
| **`dualRays`** | **yes** | no | no | **yes** | **no** |
| **`proofStatuses`** | **yes** | **yes** | **yes** | **yes** | **no** |
| `deterministic` | yes | yes | yes | yes | **no** |
| `gpu` | no | no | no | no | **yes** |
| `solvesCallerModel` | yes | yes | yes | **no** | **no** |

The two bold rows are the ones this pass decides against.

* **`dualRays`** decides the recourse refusal of section 4. Its value for
  `highs` was MEASURED by E1's math gate against
  [`benders_cut_algebra.md`](benders_cut_algebra.md)'s 2x2; its value for
  `cuopt` follows from the documented C API exposing no certificate getter of
  any kind.
* **`proofStatuses`** decides certification, section 5. cuopt is the only engine
  in this registry for which it is false, and that is not an oversight: cuOpt's
  termination vocabulary has never been measured by this campaign
  ([`engine_cuopt.md`](engine_cuopt.md) s2.2), and a status this build has not
  measured is not a proof.

---

## 4. THE RECOURSE RAY RULE (Task 2)

**At a `resourceSubproblem`, and nowhere else:**

```
   primary engine has dualRays          -> no requirement
   primary lacks dualRays, and the guarantee names a ray-capable
     fallback engine                    -> ACCEPTED
   primary lacks dualRays, and it does not
                                        -> REFUSED
                                           solver.guarantee_ray_capability_required
   a named fallback engine itself lacks dualRays
                                        -> REFUSED
                                           solver.guarantee_fallback_ray_incapable
```

Both messages NAME `dualRays`. A capability refusal that does not say which
capability turns a five-minute edit into a bisect.

**THE ROLE-LEGAL, CAPABILITY-REFUSED CASE** is the one worth stating on its own,
because a pass that checked only the role table would accept it: a guarantee
naming `cuopt` as the fallback for a recourse child passes the role table
cleanly -- cuopt IS legal at that role -- and is refused anyway on the
capability. Pinned in `pf_RefusalInventory_Engines_Tests` (which also asserts
that the ROLE code did *not* fire) and end to end by
`tests/e2e/assert_pfe_fallback.sh`.

**The rule is stated where the certificate is produced and nowhere else.** A
price child needs no certificate and a master consumes cuts rather than producing
them; a rule applied more widely than its reason would refuse documents for a
capability they never needed. Asserted directly: a ray-incapable fallback at a
price child is accepted.

### 4.1 At run time

An infeasible recourse under a ray-incapable engine re-solves under the fallback,
and **from that point the fallback is the engine of record** -- its status, its
duals, its ray, its objective, its name in the cut's source-engine tag
(`solver.ray_fallback` on the PF_LOG stderr stream). It is not a second opinion
blended with the first: a certificate is a statement about a solve, and mixing
one engine's infeasibility claim with another engine's ray would produce a cut
neither engine justified.

The trigger is narrow on purpose -- `PrimalInfeasible`, no ray in the transport,
and an engine that says it cannot produce one. An engine that solved to Optimal
needs no certificate; an engine that DID transport a ray has already answered.

---

## 5. THE CERTIFICATION RULE (Task 1)

**At a `priceSubproblem`:**

```
   a round that would CLOSE THE LOOP  (no improving column)
     AND is NOT PROVEN
     AND the binding's guarantee requires exact_required
                                     -> it may not close the loop
        onUncertified.action = fallback -> re-solve under that engine,
                                           and take THAT answer
        onUncertified.action = refuse   -> the run refuses at this round,
                                           path-scoped
```

**A round is PROVEN when `caps().proofStatuses` is true AND the status is
Optimal.** Both halves are load-bearing: an engine with no proof vocabulary
reporting Optimal is reporting a word, not a proof; an engine with a real proof
vocabulary reporting TimeLimit is reporting that it did not finish.

### 5.1 THE DECISION TABLE: engine x guarantee x round outcome

| Engine at the price child | `proofStatuses` | Round outcome | Guarantee | Action |
|---|---|---|---|---|
| symphony / clp / cbc / highs | true | Optimal, improving column | any | column enters normally |
| symphony / clp / cbc / highs | true | Optimal, **no improving column** | any | **PROVED** -- the loop may close |
| symphony / clp / cbc / highs | true | not Optimal | any | solver failure, CSV row 48 -- unchanged |
| any | true | no improving column, **forced unproven** | absent | the loop closes; nothing asked, nothing checked |
| any | true | no improving column, **forced unproven** | `exact_required` + `fallback` | **CERTIFY** under the fallback; take its answer |
| any | true | no improving column, **forced unproven** | `exact_required` + `refuse` | **REFUSE** at this round, path-scoped |
| any | any | no improving column, unproven | `best_effort` | the loop closes -- the author asked for no proof; the leaf stamps `best_effort` and the campaign settles `feasible`, unproven, exit 10 (eng1b, B94) |
| **cuopt** | **false** | no improving column | `exact_required` + `fallback` | **CERTIFY** -- always, with no hook |
| **cuopt** | **false** | no improving column | absent | the loop closes; see 5.3 |

### 5.2 WHY EVERY INHERITED LANE IS BYTE-STABLE BY CONSTRUCTION

Every engine this build runs at a price child except cuopt answers
`proofStatuses` TRUE, and no inherited document carries a guarantee. So on every
lane that existed before this pass the certification condition is false and not
one byte of behavior changes -- **by construction, not by exemption**. There is
no "skip this for the old lanes" branch anywhere, and that is deliberate: an
exemption is a thing that can be got wrong.

### 5.3 WHAT "NO IMPROVING COLUMN" IS AT THE CHILD, EXACTLY

Two halves: an EMPTY variable vector, or a NON-NEGATIVE pricing objective under
the reduced costs the round was handed.

**It is a CONSERVATIVE OVER-APPROXIMATION of DIP's acceptance test, not a copy
of it, and that was measured rather than assumed.** DIP compares the pricing
objective against the block's CONVEXITY DUAL; that dual lives on the master side,
the child never receives it, `Messenger.idl` is frozen for every live struct (the legacy HEADLIGHT_MODULE and NODES_MODULE were removed by DEAD-2), and `pf_DecompApp.cpp`'s
pricing math is frozen and is not entered, read or duplicated. On pfe001 the
child's test flags all four rounds (objectives 0, 4, 0 and 6 -- all
non-negative) while DIP accepted a column from each.

**That direction is the safe one and is the reason the test is written this
way.** Over-flagging costs a certification solve on a round that did not need
one, and the certified answer replaces the candidate's either way -- so an
over-flagged round is re-solved by an exact engine and the exact engine's column
is what the master receives. UNDER-flagging would let an uncertified round close
the loop, which is the entire failure this mechanism exists to prevent. A test
that can only be wrong by certifying too much is the only kind worth having here.

A guarantee is required for any of it to happen: a binding that asks for nothing
is checked for nothing, which is the last row of 5.1.

### 5.4 THE CERTIFIER GETS A CLEAN CONTAINER -- a defect this pass found by
### running it

The first live run of `--lane pfe-certify` returned `primal_infeasible` from a
certification solve of a model the candidate had just solved to optimality, and
the campaign then ran out its full 300-second timeout.

The cause is in the vendor source. E2's F2 branch writes the candidate's primal
into the price container via `OsiSymSolverInterface::setColSolution()` so the
downstream readers keep reading where they always read. That call reaches
`sym_set_col_solution()` (`SYMPHONY/src/Master/master.c:3953`), which installs an
**incumbent upper bound** in the SYMPHONY environment -- and computes it against
`env->mip->obj`, the objective SYMPHONY LOADED, **not** the reduced-cost
objective the round re-stamped through the Osi layer. The certifier therefore
inherited a cut-off computed from the wrong objective vector, which excluded the
whole feasible region, and SYMPHONY correctly reported that what it was asked was
infeasible.

It had never mattered before because **no lane had ever run two engines over one
price container within one round**: `pfe-mixed` gives each child ONE engine, and
every inherited lane resolves the role default at every site.

The fix is the fresh-instance rule of [`engine_runtime.md`](engine_runtime.md)
s2.1, applied to solver state left ON a long-lived container:
a fresh interface (`m_OsiSymph = OsiSymSolverInterface()`) before the
certification solve. **Reloading the model alone
was not enough, and that was measured too** -- `env->has_ub` is cleared by
`sym_set_defaults()` (reached from `sym_open_environment()`) and NOT by
`sym_load_problem()`, so the poisoned cut-off survived a reload
(`master.c:220` versus `:747`). A fresh interface closes the environment,
opens a new one and frees every array the old interface cached; `reset()`, the
interface's own documented answer, re-opens the environment but keeps those
arrays at the old model's size.

Afterwards the container stays clean: symphony answers `solvesCallerModel()`
TRUE, so the certification's own solve writes no incumbent back.

---

### 5.5 CERT1 (19.B12) -- THE STAMP USES ALPHA, AND ONLY A PROVING ENGINE SAYS `proven`

**The child now knows alpha.** The master sends each block's convexity dual
alpha_b and its `RedCostEpsilon` on every price request, as two options of the
request's `cmd_SOLVE` command (`pf.pricing.alpha`, `pf.pricing.red_cost_epsilon`;
`pf_ClaimStamp.h` says why that field -- it existed on every sample, was unused
on this path, cannot be mistaken for a column and carries the double exactly;
no IDL change). A request without them reads as alpha 0, the old stamp.

**What the stamp is.** The round's record carries `at_alpha`, the master's own
test (an empty vector, or objective - alpha >= -epsilon), and
`no_improving_column`, which gates the inline certification of 5.1, is that
test OR the zero-based test of 5.3. MEASURED at cert1 STEP 2: alpha is 1 at
DIP's Phase-I rounds, so the master's test alone called pfe001's objective-0
rounds improving (correctly -- DIP took their columns) and would have dropped
two of three certifications on every certification lane. The union never
under-flags against either test: every round the master judges closing is
certified -- including a NEGATIVE objective not below alpha, which 5.3's test
called improving (XX-012: negcost-certify's closing round, objective -4 at
alpha -4, now certified) -- and every round certified before still is.

**The proof token (XX-027, the stamp half).** Every reply now carries a token on
`retCode.value`, in every mode (`always` and no guarantee included), decided by
one pure rule, `pf_ClaimProofToken()`: `proven` only when the engine that
produced the answer -- the certifier, when a rider or the inline certification
re-solved the round, else the pricing engine -- reports `caps().proofStatuses`
AND returned a proving status (Optimal), and no test hook forced it down. A
rider no longer makes a reply `proven` by construction. The master settles a
closing claim only on `proven` (speculative_farming.md, CERT1 ADDENDUM), so
three rows of 5.1 change: a forced-unproven round with NO guarantee, a cuopt
round with no guarantee, and a `best_effort` round no longer "close the loop" --
at a candidate terminal they end the run `solver.terminal_claim_unsettled`
(`cause=unproven; claim_kind=no_policy`), exit 9. `best_effort`'s own reading
(settle, report `proofStatus: unproven`) is env1's D3, built by eng1b below.

**eng1b (19.B19b, B94) -- `best_effort` SETTLES UNPROVEN.** The carrier is the
leaf's token (env1b Q1): a leaf whose own binding says
`pf.solver.guarantee.requirement` = `best_effort` stamps an UNPROVEN claim
`best_effort` (`pf_ClaimProofToken()`'s third word), and a proven one `proven`
as before -- a proof is a proof whatever the requirement. No builder stamp and
no master mirror: the leaf holds its binding, and the census reads tokens. The
word is never read as proven: the rider confirmation and the policy block's
adjudication ask `== proven` and read it unproven. The census exempts it: the
claim is counted (`event=closing_claim_best_effort`), the run continues, and the
campaign settles `feasible` with the incumbent, `bestBound` and `gap` `null`,
`proofStatus: unproven`, exit 10, `unsettled=<service>@<round>: best_effort` at
the END of the diagnostics. A mid whose inner census was clean but for such
claims replies `best_effort` itself (mid_node_runtime.md). A policy-free
block's `unproven` claim still ends the run unsettled, exit 9. Measured:
negcost-besteffort (10058 forced unproven) `error` exit 9 -> `feasible -10`,
unproven, exit 10, `unsettled=10058@3: best_effort`; negcost-nopolicy unchanged,
exit 9; negcost-besteffort without the knob `optimal -10`, proven.

**The unprovable price binding (cert1 Q2's second half, XX-027's run half) --
NOT refused (eng1b F-2 STOPPED).** A price child bound to an engine whose
`caps().proofStatuses` is false (cuopt) with no certifier and no `best_effort`
can never close: its first clean candidate-terminal round ends the run
unsettled, exit 9. A codec rule refusing it (`solver.price_engine_cannot_prove`)
was built and measured at eng1b and reverted: it refuses pfe001's
`Pf_ecuopt_legal.problem.json`, the document the pfe-cuopt-stub lane and the
pfe-cuopt-refusal lane's probe control must ACCEPT (as SP-F5 D3 found for a
capability rule at `--deep`), so two proof-reference pairs moved. Until the
owner rules, the binding is accepted at review and fails at run time.

### 5.6 ENG1 (19.B19) -- WHAT `proofStatuses` MEANS FOR HIGHS AND CBC

`proofStatuses` TRUE is a claim that the engine's proof statuses ARE proofs. Two
of the four proving engines did not quite earn it, and eng1 made the claim true
rather than retracting it:

* **HiGHS proves at zero gap.** Its default `mip_rel_gap` 1e-4 let it declare
  `kOptimal` at a point up to 1e-4 x |objective| from the minimizer, and that
  `Optimal` became a `proven=1` column and a certifier's verdict. Both gaps are
  0 at every HiGHS MIP solve now (engine_runtime.md s2.3); no lane or ladder row
  moved in time beyond noise.
* **An unbounded MIP block is proved unbounded, under HiGHS and under cbc.**
  HiGHS's `kUnboundedOrInfeasible` and Cbc's finished-but-empty search are
  probed (the relaxation, then a zero-objective feasibility solve), and a
  feasible MIP with an unbounded relaxation is `DualInfeasible`: the price leaf
  takes env1's named terminal `solver.block_unbounded` exactly as a clp leaf
  does. A cbc leaf no longer calls an unbounded block proven infeasible (B91),
  so S-007 no longer publishes `infeasible` for an unbounded problem.
* **A Cbc tree stopped on its gap is a proof only where the gap is nothing.**
  Cbc reports a search that stopped because its incumbent came within the
  allowable gap of the best possible value as a finished one (secondary
  status 2), and `isProvenOptimal()` does not tell the two apart. The adapter's
  trees carry Cbc's own allowable gap, 1e-10, where the stop is exact; a tree
  stopped on a gap wider than 1e-9 of the objective's magnitude is `Unknown`
  with `targetGapReached` set and its incumbent handed on, never `Optimal`
  (`pf_CbcGapStopIsExact`).
* **SYMPHONY's granularity is the round's own** (engine_runtime.md s2.2): a
  proven SYMPHONY column is the round's minimizer, not one within an earlier
  round's gcd of it.

## 6. PROVENANCE (Task 3)

`perNode[].engine`, `.terminationStatus`, `.proofStatus` -- landed by W0 with
"NO PRODUCER SETS THESE YET". This pass is the producer.

**A node reports on its OWN solve and nothing else.** That is the composition
invariant `pf_Results_Types.h` opens with: the root does not and must not know
how its children solved. A child's certification is evidence on the CHILD's
PF_LOG stream, and there is no field on the wire for it to travel in --
`Messenger.idl` is frozen for every live struct (the legacy HEADLIGHT_MODULE and NODES_MODULE were removed by DEAD-2).

| Field | At a price master | At a resource master |
|---|---|---|
| `engine` | `dip` -- the coordinator that actually ran | the binding's engine |
| `terminationStatus` | the node's own status, unnormalized | the same |
| `proofStatus` | `proved` on a declared optimum, else `unproven` | the same |

**UNPROVEN NEVER SURVIVES TO A DECLARED-OPTIMAL ROOT**, asserted as its own check
in `assert_pfe_certify.sh`. At a master the two are structurally tied -- every
engine legal at either master role answers `proofStatuses` TRUE, cuopt being
refused at both -- so the assertion is a REGRESSION GUARD rather than an
independent discovery, and it is worth stating which it is.

### 6.1 WHY PROVENANCE IS GATED ON THE GUARANTEE

The obvious implementation -- always write the three fields -- was measured and
rejected. A flat root that always wrote a self-entry would grow a `perNode` array
on every clean run and fail a standing assertion in an inherited lane:

```
tests/e2e/assert_nested_scopes.sh:283
  "overall provenance: no perNode array (the root observed no intermediate node)"
```

and would move the bytes of every result document a flat price submission has
ever produced -- the exact byte-stability rule W0 built this contract on.

So provenance is written when the node has something a node actually SAID about
its certification, and in this build that is exactly when its own binding carried
a `solver.guarantee`. A binding that asked no question gets no answer and the
array stays absent. **That is "ABSENT means NOT OBSERVED" read forward**, not a
byte-saving trick.

---

## 7. WHAT IS STILL REFUSED, AND WILL STAY REFUSED

| Refusal | Kind | Why it does not retire |
|---|---|---|
| `problem.integer_resource_recourse` | soundness | integer recourse provides no LP duality; the cuts would be INVALID rather than weak |
| Substitute on a resource child | soundness | there is no surrogate for a CUT |
| cuopt at a `resourceMaster` (inventory E2) | **capability** | `caps().mip` is false. A GPU does not give the adapter a MIP -- see section 1 |
| cuopt / `kind: gpu` (inventory 7, 8) | **CONDITIONAL** | probe-gated at E3; both branches pinned. Unchanged by this pass |

The MIP-beta entry stays UNCONDITIONAL **regardless of guarantee
configuration**. A guarantee is a statement about how good an answer must be, not
a license to obtain it from a surface no adapter test has exercised.
