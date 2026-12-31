# The capability-expansion campaign: close

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This memo closes the Track-1 capability-expansion campaign. It records what
this build EXECUTES, what it REFUSES and by what name, what is owed upstream to
Ted, and the roadmap ledger the next campaign starts from.

It is deliberately short on narrative and long on names. Every capability below
is backed by a green lane and every refusal by a named test; where something is
believed rather than proved, it says so.

---

## 1. What executes

| Capability | Proof |
|---|---|
| Flat price-directed decomposition (Dantzig-Wolfe), legacy submission | `run_scenario.sh --scenario pf001 / pf002` |
| The same, generalized `pf.problem_definition.v1` submission | `run_generalized.sh` (pf002g -- the byte sentinel) |
| Durable service reuse: one constellation, two campaigns | `run_reuse.sh` |
| Degraded pricing with policy resolution | `run_scenario.sh --degrade sub2 --degrade-mode pre-solve` |
| NESTED price decomposition: a mid that is subproblem and master at once | `run_nested.sh` (pf003m, oracle 5.0) |
| A live control plane: pause / resume / stop / start / request_results | `run_nested.sh --command-variant 1` |
| Spot updates against a RUNNING system | `run_nested.sh --update-lane` |
| RESOURCE-directed decomposition (Benders), flat | `run_resource.sh` (pf004b, oracle 40.0) |
| The same, failing loudly when a child is gone | `run_resource.sh --degrade robot_b` (exit 9) |
| **Per-master results return** (`returnScopes`) | `run_nested.sh --scopes-lane` |
| **MIXED composition: price-directed root over a resource-directed mid** | `run_nested.sh --mixed-lane` (pf005x, oracle 5.0) |
| **The same, with the composed failure chain resolved** | `run_nested.sh --mixed-lane --mixed-degrade robot_r1` |
| **Nested fault matrix: a failure UNDER the mid, substituted** | `run_nested.sh --degrade C1 --degrade-policy substitute` |
| **The same, ABORTED at both levels: the mid aborts on C1, the root aborts on the mid** | `run_nested.sh --degrade C1 --degrade-policy abort` (exit 9, path-scoped cause) |

Every objective above is checked against an INDEPENDENT oracle: a
hand-flattened monolith, CLI-compiled with the vendored Zimpl and solved with
the vendored SYMPHONY, cross-checked with the vendored cbc. No lane's expected
value was ever read off the system that produces it.

---

## 2. What refuses, by name

The list is `tests/unit/pf_RefusalInventory_Tests.cpp`, verbatim, and it is the
inventory this campaign closes on:

```
 1  resource-over-price mid                        NOTE
 2  lagrangian binding                             NOTE
 3  primal_subgradient binding                     NOTE
 4  integer resource recourse                      REFUSAL
 5  Substitute on a resource child                 REFUSAL
 6  engine highs                                   NOTE
 7  engine cuopt                                   NOTE
 8  kind gpu                                       NOTE
 9  hybrid downward mixing                         REFUSAL
10  returnScopes naming a non-master               REFUSAL
11  price-over-resource mid, nonzero pf_theta      REFUSAL
12  nested-RESOURCE tree                           NOTE
```

**Superseded on three entries.** The file now reads `6 engine highs RETIRED at
E2 (was NOTE)`, `7 engine cuopt CONDITIONAL at E3 (was NOTE)` and `8 kind gpu
CONDITIONAL at E3 (was NOTE)`. The block above is the inventory as this
campaign closed on it.

A NOTE is a `runtimeCompatibilityNote`: the document is VALID and this runtime
cannot execute it, so `pf_Submit_Flow` refuses it at publish. A REFUSAL is a
diagnostic code: the document asks for something UNSOUND and is rejected at
parse or at build.

Each entry asserts the EXACT note text or the EXACT code, not merely that
something was refused -- "it was refused" is satisfied by a document that was
invalid for an unrelated reason, which is how a control silently stops testing
what it names.

**The purpose of the file, in one sentence: a silent capability claim cannot
appear without failing a named test.** A refusal has no lane, produces no
output, and costs nothing to lose; a future edit that widens a predicate by one
condition retires a refusal by accident, and without this file nothing would
say so.

---

## 3. Owed upstream (Ted)

### 3.1 The `solveRelaxedAll` memo -- unchanged

`docs/design/dip_batch_pricing_memo.md` stands as written. The batch-pricing
path publishes every block's request before waiting on any reply, which is what
makes concurrent distributed pricing possible at all; DIP's own
`solveRelaxed()` contract is one block at a time. The memo records the reading
of the vendored source that justified the override and the measurement that
confirmed the overlap. Nothing in N6 touched it, and nothing in N6 changes what
it asks for.

### 3.2 The DecompApp ownership question -- with N2c's evidence attached

A `pf_DecompApp` cannot be deleted once DIP has built an algorithm over it:
`~DecompApp` frees `m_objective`, `m_modelR` and `m_modelC` while
`DecompAlgoPC` has already released some of those, and the process aborts with
a measured double free. So a retired app is ABANDONED rather than deleted.

At a ROOT this costs one abandoned app per submission. **At a MID it costs one
per PRICING EVENT**, because a mid initializes a fresh app for every reduced-cost
vector its parent sends. That is the number `PF_DECOMPAPP_NULL_MEMBERS`
experiments on and the `run_nested.sh` cost accounting measures (VmHWM, taken
before teardown because a dead process has no `/proc` entry).

The question for upstream: can `DecompApp` be given a documented ownership
contract -- either it owns its model members or the algorithm does -- so that a
long-running service can retire an app rather than leak it? Untangling it
downstream means changing DIP's ownership, which this campaign's rules put out
of bounds.

The composed path does NOT add to this: a resource mid builds a
`pf_BendersMaster`, which owns its `OsiSolverInterface` and is deleted cleanly
every round.

---

## 4. The roadmap ledger

| Item | Why it is not here | What it unblocks |
|---|---|---|
| **Multi-cut Benders** (one `pf_theta_<child>` per child) | aggregation is CORRECT but converges more slowly; needs a schema decision about how per-child epigraphs are named and declared | faster convergence at wide fan-out |
| **Recourse-cost promotion** | nothing chooses the weight at which a mid's recourse cost enters a column its parent is already paying for at its own prices; the field does not exist | inventory entry 11; and it is a PREREQUISITE for resource-over-price |
| **Resource-over-price composition** | the cut a mid would return must be certified against the true inner subproblem, not against a restricted master that merely ran out of columns. See `mixed_composition.md` section 7 | inventory entry 1 |
| **Nested-resource trees** | nothing relays an allocation through an intermediate resource node | inventory entry 12 |
| **Fixture refinements** | `pf005x` uses literals rather than data files, has one option pair per child, and one placement per boundary; the several-placements-per-boundary path is written but unexercised | wider coverage of the code already built |
| **The machine-vocabulary rename window** | `tests/fixtures/pf_solver_state_transitions.csv` is frozen at 76 rows; the sanctioned extension window is spent. Several row/action names still read as price-only (`resume_rmp_iteration_with_subprob_solutions` now also serves resource rounds) | a table whose names match both paradigms |
| **SYMPHONY warm start** | subproblem solves restart cold each round | subproblem throughput |
| **`highs` / `cuOpt` engines** | not linked | inventory entries 6, 7 |
| **Benders cut-pool warm start at a mid** | a feasibility cut is objective-independent and could survive a pricing event, but only while the recourse models are unchanged, and nothing tracks that | roughly one round per pricing event |
| **A pause against a live resource master** | the round-boundary hook is the price master's own and runs every round, but no `cmd_PAUSE` has been published at a resource master over DDS | control plane parity across paradigms |
| **`--command` / `--update` against a resource constellation** | the control-plane and spot-update lanes are price-only | control plane parity |

---

## 5. The disciplines this campaign leaves behind

Recorded because they are what made the results trustworthy, and because they
are cheap to lose:

* **The oracle is always independent.** A hand-flattened monolith solved by a
  different binary. A number the system produces is never the number it is
  checked against.
* **The near miss is designed in.** `pf003m`'s optimum is worse than the sum of
  the independent minima; `pf005x`'s oracle is 5 and the answer a broken
  composition gives is 4. A fixture whose right and wrong answers coincide
  proves nothing.
* **Participation is asserted as EQUALITY per boundary.** DIP prices an
  unanswered block locally and reproduces the known-good objective exactly, so
  a correct number is not evidence that anything was distributed.
* **Absent means NOT OBSERVED, never CLEAN.** Written into
  `pf_Results_Types.h` verbatim and asserted in both directions.
* **A retirement is earned by a green lane, never by a code reading**, and the
  test that pinned the note is FLIPPED rather than deleted, so the retirement
  is proved rather than merely no longer contradicted.
* **Two-level rules name which level is authoritative.** Document checks over
  model text are PROXIES and say so; the compiled model is the authority.
* **Byte stability is the default.** Every additive field is emitted only when
  set, so a document produced before the field existed is produced identically
  after.
