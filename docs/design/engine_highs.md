# HiGHS on the engine seam

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The fourth engine, and the first one that is not an Osi engine. This memo
records the pin, the measurement that had to come before any adapter code, the
transport that measurement forced, and what E2 has to do to earn the right to
run it.

**HiGHS is BUILT and PROVEN in this pass, and still REFUSED at submit.** Those
are two decisions and they are deliberately kept apart; section 6 is the
argument.

---

## 1. The pin

| | |
|---|---|
| Project | HiGHS |
| Upstream | `https://github.com/ERGO-Code/HiGHS` |
| Release tag | **`v1.15.1`** -- the latest stable release tag |
| Commit | `04024d701f79feb8e2f18bc3df0dffc04ef05088` |
| Commit date | 2026-07-02 09:42:37 +0300 |
| Subject | `Merge pull request #3127 from ERGO-Code/latest` |
| License | **MIT** |
| License file | `~/dev/vendor/install/highs/share/highs/LICENSE.txt` (staged by the vendor script from the source root's `LICENSE.txt`) |
| Source | `~/dev/vendor/src/highs` -- pristine, never edited |
| Install | `~/dev/vendor/install/highs` |
| Vendor script | `tests/tools/highs_vendor.sh` (idempotent; `--check`, `--rebuild`) |

Build flags, recorded because a static PIC Release is not the default and the
choice has consequences:

```
-DCMAKE_BUILD_TYPE=Release
-DBUILD_SHARED_LIBS=OFF                  static
-DCMAKE_POSITION_INDEPENDENT_CODE=ON     PIC
-DBUILD_TESTING=OFF
-DZLIB=OFF
-DCMAKE_INSTALL_PREFIX=~/dev/vendor/install/highs
```

Static, because the harness launches services from a refreshed directory and a
shared HiGHS would be one more artifact to stage and one more way for a lane to
fail for a reason that has nothing to do with the code. PIC, because the archive
is linked into targets that are themselves built PIC.

**Why the tag rather than a commit.** The Zimpl pin
(`vendor_patches/zimpl/README.md`) had to fall back to a hash because the
version it needed was unreleased. HiGHS has a real release tag carrying the
version this pass wants, so the pin is the TAG -- resolved to a commit hash in
the script, so that a retagged upstream cannot silently move the build.

**Why MIT matters here.** The rest of this build links COIN-OR components under
the EPL. HiGHS being MIT is what lets it sit beside them without reopening the
release-boundary question, and the license file is staged into the install so
that story has an artifact rather than a recollection.

---

## 2. THE MATH GATE, which came first

`tests/unit/pf_EngineHighs_MathGate_Tests.cpp` was written, built and passed
**before `pf_Engine_Highs.cpp` existed**. That ordering is the pass's central
discipline, and it is the N5a procedure repeated: the orientation of a solver's
duals and rays is the one property no derivation settles, and a cut built from a
ray that is the wrong way round is still a cut. The master installs it and the
campaign converges to a confident wrong answer.

The instance is the one worked by hand in
[`benders_cut_algebra.md`](benders_cut_algebra.md) section 2, so HiGHS is
measured against numbers that existed before either engine did.

### 2.1 What was measured

| Quantity | Hand-computed (memo s2) | HiGHS v1.15.1 returned | Verdict |
|---|---|---|---|
| Primal at `y=(1,1)` | `x = (2, 2)` | `(2, 2)` | matches |
| Objective at `y=(1,1)` | `16` | `16` | matches |
| Row duals at `y=(1,1)` | `u* = (3, 5, 0)` | `(3, 5, -0)` | **matches, no flip** |
| Optimality cut | `theta + 6 y1 + 5 y2 >= 27` | same | matches |
| Farkas ray at `y=(0,0)` | `r = (1, 1, 1)` | `(1, 1, 1)` | **matches, no flip** |
| Feasibility cut | `2 y1 + 1 y2 >= 2` | same | matches |
| MIP duals | must not be trusted | `dual_valid = false` | HiGHS agrees |

**THE FINDING: HiGHS needs no sign correction.** For `>=` rows in a
minimization its row duals and its dual ray already arrive in this build's
convention -- the same orientation Clp produces. That is a measurement, and it
is the reason the normalization in section 3 is an identity on every row of
every model this build currently solves.

The gate does not stop at the hand numbers. It also builds the same 2x2 in Clp,
extracts Clp's ray through the proven `pf_FarkasRayFromSolver()`, and compares
the two engines' cuts coefficient by coefficient. So the claim rests on two
independent comparisons rather than on HiGHS's documentation.

### 2.2 The status mapping

Asserted as a total function over the HiGHS status enum, and separately *reached
for real* on four statuses (Optimal, Infeasible, Unbounded, IterationLimit).

| HiGHS status | seam `pf_EngineStatus` | `proofStatus` |
|---|---|---|
| `kOptimal` | `Optimal` | `proved` |
| `kInfeasible` | `PrimalInfeasible` | `proved` |
| `kUnbounded` | `DualInfeasible` | `proved` |
| `kUnboundedOrInfeasible` | MIP (eng1): probed -- `PrimalInfeasible`, `DualInfeasible`, or `Unknown`; LP: `Unknown` | the probe's answer: `proved`, or `unproven` |
| `kIterationLimit`, `kTimeLimit`, `kSolutionLimit`, `kInterrupt`, `kMemoryLimit`, `kObjectiveBound`, `kObjectiveTarget`, `kUnknown` | `Unknown` | `unproven` |
| `kNotset`, `kLoadError`, `kModelError`, `kPresolveError`, `kSolveError`, `kPostsolveError` | `NotSolved` | `not_applicable` |

`kUnbounded` maps to `DualInfeasible` because that is what the asking site means
by it: `pf_BendersMaster`'s LP branch treats an unbounded master before the
first optimality cut as a real, reportable outcome via
`isProvenDualInfeasible()`.

`kUnboundedOrInfeasible` is deliberately **not** folded into either neighbor.
The solver is declining to say which, and inventing the answer is exactly the
failure the seam exists to prevent. Since eng1 the MIP verb does not invent it
either: it ASKS, with two solves HiGHS does prove -- the LP relaxation, then the
MIP with a zero objective -- and maps only what those prove
([`engine_runtime.md`](engine_runtime.md) s2.3). Since eng1 the MIP verb also
sets `mip_rel_gap` and `mip_abs_gap` to 0, so `kOptimal` from it is a proof.

`proofStatus` uses W0's closed vocabulary
([`workbench_contract.md`](workbench_contract.md) s2.7). The distinction that
memo draws is the one that matters here: **`unproven` and "not observed" are
different facts.** A limit-terminated solve *said* something -- it said it did
not finish.

The time-limit row is pinned in the table but **not** raced on a clock: the live
check accepts either `kTimeLimit` or a completed `kOptimal` and asserts the
mapping for whichever occurred, so a fast machine cannot make the suite flaky.
The iteration-limit case uses a limit of **zero**, which is deterministic.

### 2.3 A hazard found while measuring

`Highs::getDualRay()` fills **`num_row_`** entries.
`Highs::getDualUnboundednessDirection()` fills **`num_col_`** entries. Sizing
the second buffer by the row count overruns the heap -- it did, during this
pass's measurement, and glibc caught it at exit while ASan did not. This build
uses `getDualRay()`, and the hazard is recorded in the adapter beside the call.

---

## 3. The normalization rule

Stated once, implemented twice (the gate states it; `pf_Engine_Highs` applies
it), and cross-checked by the parity suite so the two cannot drift.

1. **A `'L'` row's multiplier is negated.** The row was negated into `>=` form
   when the linking system was built, so its dual or ray entry is negated to
   match. This is the same rule `pf_BendersCuts.cpp:417-420` and `:475-478`
   apply to Osi output.
2. **A RAY's overall sign is fixed once, as a whole**, by requiring the `>=`
   rows' multipliers to be non-negative -- the Farkas certificate for this
   convention. Same as `pf_BendersCuts.cpp:427-437`.
3. **Duals are NOT rescaled.** A ray is defined only up to positive scaling and
   the feasibility cut is invariant under it; a dual's scale is *not* free -- it
   is fixed by strong duality against the reported recourse cost.

**Measured consequence:** on `>=` rows, steps 1 and 2 are the identity for
HiGHS. The rule is applied rather than skipped because a `'L'` row genuinely
needs step 1 and a future model will carry one.

---

## 4. Transport

> This section is the record PASS DELTAS (4) requires: which shape was chosen,
> why, and what fills it.

### 4.1 The problem E0 left open

E-track pass 0 deliberately did not return duals or rays from `solveLp()`, and
its reasoning (`engine_seam.md` s2.1) was sound *for the engines it had*: every
engine was an Osi engine, the caller already held the model, and
`pf_RowDualsFromSolver()` / `pf_FarkasRayFromSolver()` read the values straight
off it. Returning copies nobody consumed would have been speculative surface.

HiGHS breaks that, and **structurally rather than as a matter of taste**.
`pf_Engine_Highs` does not solve the caller's `OsiSolverInterface`. It *reads*
that model, builds an equivalent `HighsLp`, and solves the HiGHS copy. After a
HiGHS solve the Osi model holds no solution at all -- so the two helpers applied
to it would return the *previous* solve's values, or nothing. **The values have
nowhere to travel except through the result.**

### 4.2 The two candidate shapes

DELTAS (4) offered:

* **(a)** optional `dual[]` / `ray[]` / `reducedCosts[]` on
  `pf_EngineSolveResult`, filled when caps allow;
* **(b)** additive array-based entry points on `pf_BendersCuts` consuming raw
  vectors.

### 4.3 The choice: (a), and why (b) would have been the wrong half

**Shape (a) was taken.** Three reasons, in the order they decided it:

1. **The array-based entry points shape (b) proposes ALREADY EXIST.**
   `pf_MakeFeasibilityCut()` takes a `std::vector<double>` ray, and
   `pf_MakeOptimalityCut()` takes a `std::vector<double>` of duals. The cut
   *arithmetic* was never Osi-coupled. What is Osi-coupled is only the two
   **extraction** helpers -- and extraction is precisely the part an engine
   should own, because only the engine knows where its own solver keeps them.
   Shape (b) would have added a second set of entry points parallel to the ones
   already there.
2. **Shape (a) leaves `pf_BendersCuts` byte-untouched by CONSTRUCTION**, not by
   care. The file's existing Osi entry points and its hand-computed 2x2 unit
   were required to stay unchanged; under (a) the question never arises,
   because the file is not edited at all. That is a stronger guarantee than an
   additive edit reviewed for additivity.
3. **It puts the normalization where the knowledge is.** An engine that filled
   the transport in its own native orientation would be handing the cut algebra
   a sign error. Under (a) the adapter normalizes, the transport is documented
   as carrying this build's convention, and the parity suite asserts it. The cut
   algebra keeps assuming the convention rather than re-deciding it per engine.

### 4.4 What landed

Appended to `pf_EngineSolveResult` (E0's per-method inventory comments were left
intact; the block is an addition):

```cpp
bool                hasDuals = false;
std::vector<double> duals;           // one per row, >= convention
bool                hasRay = false;
std::vector<double> ray;             // one per row, r >= 0 on >= rows
bool                hasReducedCosts = false;
std::vector<double> reducedCosts;    // one per column
```

**The flags are not redundant with emptiness.** `false` means NOT OBSERVED --
this engine did not report the quantity -- which is a different fact from an
empty vector, and it is the same distinction W0 draws for per-node provenance.
A reader that collapses them has invented evidence.

| | fills the transport? |
|---|---|
| `highs` | **yes** -- duals + reduced costs on a solved LP, ray on a proven-infeasible LP, **nothing on a MIP** |
| `clp`, `cbc`, `symphony` | **no** -- every flag false, every vector empty |

**No existing call site reads it.** The Osi sites keep reading duals off their
own models exactly as before, which is what keeps the inherited lanes
byte-stable -- and that byte-stability is the evidence, not the intention.

### 4.5 What the parity suite proves about it

`pf_EngineHighs_Parity_Tests` runs a **non-degenerate** 3x3 LP (hand-solved in
its own header: `x = (2.6875, 3.0625, 1.5625)`, objective `44.3125`, duals
`(1.375, 1.1875, 1.0625)`) and compares:

* **HiGHS duals read THROUGH the new transport** against
* **Clp duals read the naked Osi way, off the model** --

the asymmetry DELTAS (4) asks for, so the new path is checked against the
established one rather than against itself.

Non-degeneracy is *asserted, not assumed*, and it is the load-bearing property:
two LP solvers agree on the optimal objective of any well-posed LP, but on a
primal-degenerate optimum there is a whole face of optimal duals and each solver
may return a different vertex of it. The instance has every primal variable
strictly positive and every row tight with a strictly positive dual -- strict
complementarity -- which forces both optima to be unique. A future edit that
perturbs the data into degeneracy fails loudly here instead of producing a
mysterious dual mismatch.

---

## 5. The adapter, and the one structural difference

`pf_Engine_Highs` implements the E0 interface, but it is not shaped like the
other three wrappers.

| | clp / cbc / symphony | highs |
|---|---|---|
| Model it solves | the caller's `OsiSolverInterface` | a `HighsLp` **built from** the caller's model |
| Caller's model after the solve | carries the solution | **untouched** |
| How answers get back | read off the model | through `pf_EngineSolveResult` |
| `createOsi()` | clp yields one; cbc NULL | **NULL** -- there is no Osi interface of HiGHS's kind in this build |
| Warm start | clp warm-starts | **cannot** -- fresh `Highs` per solve |

**Fresh instance per solve**, like cbc and for the same reason: there is no
`Highs` member on the class, so there is nowhere to cache a stale basis or tree.

**`warmStart` is accepted and ignored, and says so.** `caps().warmStartPrimal`
and `caps().warmStartDual` are both `false`, so a caller learns it in advance
rather than by measuring a solve that did not warm start.

**The caller's model is never mutated** -- not its bounds, not its basis, not
its solution. That is what makes this wrapper safe to add while the seam's Osi
sites stay untouched.

### 5.1 The capability table

| cap | value | why |
|---|---|---|
| `lp`, `mip` | true | both exercised |
| `duals` | true | reached and orientation-checked in the math gate |
| `reducedCosts` | true | `col_dual`, transported and asserted zero at a strictly-interior optimum |
| `dualRays` | true | **the math gate's central finding** -- a usable Farkas ray is obtainable |
| `warmStartPrimal`, `warmStartDual` | false | fresh instance per solve |
| `mipStarts` | false | no site supplies one |
| `proofStatuses` | true | the section 2.2 mapping |
| `deterministic` | true | single-threaded defaults, fresh instance, no time-based termination configured |
| `gpu` | false | as on all four |

---

## 6. Registered is not executable

`describeAll()` now reports a fourth key per engine, `executable`, and `highs`
is the first engine for which it is **false**.

The two facts are separate on purpose:

* `pf_SolverEngineRegistry::isRegistered("highs")` -- **true**. The backend is
  built, linked, and proven against the cut algebra.
* `pf_ProblemInput::solverEngineIsExecutable(Highs)` -- **false**, unchanged.
  A document naming `engine: highs` is still refused at submit, with the note
  `pf_ProblemGraph_Builder` has always emitted.

Collapsing them would force a choice between shipping an unproven engine and
hiding a proven one, and the registry would lose the ability to describe the
state the build is actually in. Track 1's consumer can now explain a refusal by
pointing at the snapshot instead of hard-coding a second list of names that
would drift out of step.

**R14 is intact.** `pf_RefusalInventory_Tests.cpp` was not touched by this pass
and still passes; it remains the owner of the refusal's exact message. The
parity suite pins the *precondition* that message rests on, so a future edit
that quietly flipped `solverEngineIsExecutable()` fails a second target too.

### 6.1 One assertion flipped, and it was not a refusal

E0's `pf_SolverEngine_Tests` asserted `highs is not registered yet` and `three
engines are registered`. Registering the backend contradicts both. They were
**flipped, not deleted** -- the W0 ruling in `workbench_contract.md` s3.1: the
retirement is then *proved* rather than merely no longer contradicted. The
flipped case now asserts the sharper statement -- registered **and** not
executable -- and the sorted-order check was extended rather than relaxed, so a
registry that appended `highs` instead of inserting it in order still fails.

---

## 7. What E2 has to do to retire the refusal

The refusal is what remains, and it is not retired by wanting it retired. In
dependency order:

1. **Runtime selection.** No call site dispatches on `highs` today; the four
   seam sites resolve the names they always did. E2 has to make
   `m_Config.engine` able to select it and decide what the Benders container is
   when the engine is not an Osi engine at all -- the master is currently *held*
   in Clp as a standing correctness rule, and HiGHS reading that container is
   the arrangement this pass built for.
2. **A consumer for the transport.** `pf_ResourceDrive` / the resource child
   read duals off the model. To run a resource child on HiGHS, that read has to
   become "take them from the result when the engine filled them, otherwise read
   the model" -- one branch, at one site, and the parity suite is already the
   proof that both sides produce the same numbers.
3. **The `refuse`/`fallback` machinery of `solver.guarantee`.** W0 landed the
   contract (`workbench_contract.md` s2.6) and pinned
   `solver.guarantee_not_executed` as **E4's** to retire. HiGHS's honest
   `proofStatuses: true` and the section 2.2 mapping are what a
   `exact_required` guarantee would be decided against -- so E4 wants section
   2.2 to be *the* table, not a table.
4. **Per-node provenance.** `engine`, `terminationStatus` and `proofStatus` exist
   on the results envelope and **no producer sets them** (W0 s2.7). HiGHS is the
   natural first producer: it is the engine whose termination status is most
   worth reporting, because it is the one with a real limit vocabulary. Absent
   must keep meaning *not observed*.
5. **Then, and only then, flip the refusal** -- by flipping the pinned case in
   `pf_RefusalInventory_Tests.cpp`, never by deleting it.

A capability-driven refusal is still the most valuable thing to build on this
seam (`engine_seam.md` s8.5), and `executable` is the first field that makes it
expressible: the refusal can now be *derived* from the snapshot rather than
restated beside it.

---

## 8. Not done in this pass

* **No runtime selection.** `engine highs` stays refused;
  `pf_RefusalInventory_Tests.cpp` is untouched. The E0-converted runtime files
  (`pf_BendersMaster.cpp`, `pf_SubprobService_Solver_Manager.cpp`) were read-only
  this pass and have no code change.
* **No warm start**, and `caps()` says so rather than implying it.
* **No objective offset** is carried across from Osi. No inventoried site sets
  one, and Osi's offset sign convention differs between implementations; the
  adapter states this rather than defaulting silently.
* **`getDualRaySparse()` and `getPrimalRay()` are not used.** Nothing asks for
  them; a method here would be a claim some lane exercises it.
* **`pf_BendersCuts` is unchanged** -- section 4.3, reason 2.
