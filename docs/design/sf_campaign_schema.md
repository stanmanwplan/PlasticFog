# The Speculative Farming campaign: schema ratchet ledger

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the ledger the Speculative Farming (SF) campaign retires from. It is the
successor to [`we_campaign_schema.md`](we_campaign_schema.md), which is **FINAL
and untouched**: that memo is the closed record of the Workbench & Engines
campaign, stamped FINAL at the M1 close, and nothing in this campaign edits it.
Where a fact is inherited rather than new, this file names the section of that
memo it comes from and does not restate it.

Seeded by pass **SF0** (the contract) with the additions of its Tasks 1 through
5. Every later pass of this campaign appends here.

The shape and semantics of every block below are in
[`speculative_farming.md`](speculative_farming.md). This file is the **ledger**:
what was added, what is withheld, and by which pass it stops being withheld.

---

## 1. THE CAMPAIGN

| | |
|---|---|
| **Base** | `we-complete-v1` -- the WE campaign-close tip, `M1: campaign close` |
| **Branch line** | `sf/base`, from which each pass forks its own branch (`sf/s0-contract` is SF0's) |
| **Report stems** | `~/pf_run_reports/sf_pass0_*.md` .. `sf_pass4_*.md`, one per pass |
| **Ledger** | this file. `we_campaign_schema.md` is closed; a later campaign opens its own |

### 1.1 The passes

| Pass | Stem | What it lands | State |
|---|---|---|---|
| **SF0** | `sf_pass0` | **THE CONTRACT.** `solver.speculation` and `solver.guarantee.certification.policy` become spellable and validated; every executable form is refused by a ratchet entry naming its retiring pass; the design memo and this ledger. **ZERO runtime behavior** | **LANDED at SF0** -- `81290d9`; retired nothing, by design (s2.6) |
| **SF1** | `sf_pass1` | **THE MATHEMATICS, THE PURE HELPERS AND THE FIXTURE.** `pf_SpeculationPrng.h` and `pf_ColumnVerifier.h` with golden units, and `pfe006` authored, hand-solved end to end and dry-run validated. **ZERO runtime behavior and no lane** | **LANDED at SF1** -- `8b511d9`; retired nothing (s2.7) |
| **SF2** | `sf_pass2` | **retires entry S1.** Speculative farming executes: K sequential exchanges, perturbation, distinctness, admission, the farm stamp. Earned by lane `pfe006-farm` | **LANDED at SF2** -- `63d4897`; **S1 RETIRED** (s2.8) |
| **SF3** | `sf_pass3` | **retires entries S2 and S3.** Proof debt executes: the policy modes, the debt ledger, candidate-terminal interception, audit failure and escalation, and the `PF_PRICING_FORCE_FALSE_EMPTY` hook. Earned by lanes `pfe006-debt`, `pfe006-sampled`, `pfe006-escalate` | **LANDED at SF3** -- `59b4985`; **S2 and S3 RETIRED** (s2.9) |
| **SF4** | `sf_pass4` | **THE CAMPAIGN CLOSE.** The two gated cuOpt twins run on a real device; SF3's Deviation 7 discharged; [`sf_campaign_close.md`](sf_campaign_close.md) landed; this ledger stamped FINAL. **EDITS NO SOURCE FILE and relinks nothing** | **LANDED at SF4**; retired nothing, by design (s2.10) |

**`pfe006` does not exist yet and SF0 does not create it.** Every lane named in
the retiring-pass column above is a lane the retiring pass must BUILD. Naming a
lane in a refusal message before the lane exists is the standing discipline:
the refusal states what would have to be true for it to go away, and the fixture
directory is created by the pass that earns the retirement, never by the pass
that promises it.

### 1.2 The rule this ledger enforces

Inherited verbatim, through `we_campaign_schema.md` s1, from the
capability-expansion campaign:

> A definition the runtime cannot execute must produce a refusal and be
> declined at submit, rather than be half-executed.

and its companion:

> A retirement is earned by a green lane, never by a code reading, and the test
> that pinned the refusal is FLIPPED rather than deleted, so the retirement is
> proved rather than merely no longer contradicted.

**This ledger only ADDS.** No pass of this campaign may delete or weaken an
entry here, or in `we_campaign_schema.md`, or in
`capability_expansion_schema.md`, or in any refusal-inventory test. A pass that
earns a retirement marks the entry retired and names the green lane that earned
it; the row stays.

---

## 2. PASS SF0 -- what it ADDS

SF0 is a contract pass. It changes **no runtime behavior**: it lands the schema
shape and the semantic rules both later passes need, and refuses every
capability behind them. It adds **no CSV transition row** (the 76-row table in
`tests/fixtures/pf_solver_state_transitions.csv` is frozen and is unmoved at
76), **no results-envelope field**, **no option pair or node attribute on the
DDS wire**, and **no lane**.

### 2.1 Schema additions (Task 1)

| Addition | Where | Optional? | Materialized by default? | Emitted into canonical JSON? |
|---|---|---|---|---|
| `speculation` | `$defs/solver` | yes | no | **no** -- see 2.2 |
| `certification` | `$defs/solverGuarantee` | yes | no | **no** -- see 2.2 |

`schemaVersion` stays `pf.problem_definition.v1`. The test is
`capability_expansion_schema.md` section 1's, applied unchanged and inherited
through `we_campaign_schema.md` s2.1: every addition is optional and no existing
field changed meaning.

### 2.2 THE NO-CARRIAGE RULE, which is this pass's sharpest property

**SF0 lands the two blocks in the SCHEMA and in the VALIDATOR, and nowhere
else.** They have no C++ struct member, they are not carried through
canonicalization, and they are not emitted into any canonical document. That is
not an oversight and it is not a deferred half of the work; it is what makes the
zero-behavior claim structural rather than empirical:

* **Every `speculation` block is REFUSED** -- semantically if it is illegal for
  its role or its engine, by ratchet entry S1 if it is legal. A refused document
  never reaches canonicalization, so there is nothing for canonicalization to
  carry.
* **Every `certification` block is REFUSED except `mode: always`**, and
  `mode: always` is by definition **semantically identical to the block being
  absent** -- it is today's E4 behavior spelled out. So the one accepted form
  is the one form whose omission from canonical bytes loses no information.

**No accepted form carries information that canonical bytes could lose.** The
one exception is a `seed` written beside `mode: always`, where the seed is never
consulted because nothing samples; it is reported as a WARNING rather than
discarded silently (2.5).

Emission -- of canonical fields, of DDS option pairs, of node attributes --
lands with each RETIRING pass, beside the machinery that reads it. A field
emitted before anything reads it is a shape no test can hold to account.

### 2.3 The refusals SF0 adds -- THE RATCHET

Three entries. All are NOTE-shaped in nature (a farm and a debt policy are valid
things to ask for; this build simply does not execute them) and REFUSAL-shaped
in mechanism, because the note emitter lives in `pf_ProblemGraph_Builder.cpp`,
which this pass does not own -- the same substitution `we_campaign_schema.md`
s2.3 records for W0's seven. The substitution is strictly **tighter, never
looser**: every document refused here was already refused before this pass, when
the keys did not exist and `additionalProperties: false` rejected them. So no
document's outcome changed.

| Entry | Refusal | Code | Kind | Landed | Retires at | Lane(s) | Status | Pinned by |
|---|---|---|---|---|---|---|---|---|
| **S1** | `solver.speculation` present on a semantically LEGAL binding | `solver.speculation_not_executed` | **ratchet** | **SF0** | **SF2** | `pfe006-farm` | **RETIRED at SF2 -- lane pfe006-farm** | `pf_RefusalInventory_Engines_Tests.cpp` |
| **S2** | `certification.policy.mode: terminal_only` | `solver.certification_mode_not_executed` | **ratchet** | **SF0** | **SF3** | `pfe006-debt` | **RETIRED at SF3 -- lane pfe006-debt** | `pf_RefusalInventory_Engines_Tests.cpp` |
| **S3** | `certification.policy.mode: sampled` | `solver.certification_mode_not_executed` | **ratchet** | **SF0** | **SF3** | `pfe006-sampled`, `pfe006-escalate` | **RETIRED at SF3 -- lanes pfe006-sampled, pfe006-escalate** | the same |

**S2 and S3 share one code and are two entries**, which is the
`run_spec.mode_not_executed` precedent applied unchanged: W3, W4 and W5 were
three ledger entries behind one code, distinguished by the mode the message
names and retired by different lanes. The code answers "which rule refused
this"; the entry answers "which pass makes it stop". They are different
questions and the ledger is where the second one is answered.

**Every message NAMES the pass that retires it and the lane that will earn it**,
so a reader who hits one learns that it is deliberate, when it stops being so,
and what will have to be green for that to happen.

### 2.4 The semantic rules SF0 adds -- THESE NEVER RETIRE

Document errors rather than withheld capabilities. They are **not ratchet
entries**: they survive SF2 and SF3 unchanged, and a test file that pinned only
the ratchet would lose them the moment its entries flip. Both are pinned on
**both branches** -- the refusing case and the accepted case -- because a rule
asserted only where it fires is satisfied by a predicate hard-wired to true.

| Rule | Code(s) | Kind | Landed | Retires | Never retires because |
|---|---|---|---|---|---|
| A `speculation` block is legal ONLY at a `priceSubproblem`, and only under an engine whose capabilities include **lp** | `solver.speculation_role_incompatible`, `solver.speculation_lp_capability_required` | **semantic** (role: legality; engine: capability) | **SF0** | **never** | A farm perturbs a REDUCED-COST VECTOR, which exists only at a price subproblem: there is no such vector at a master, and a resource child receives an allocation rather than prices. And a perturbed price vector is solved as an LP -- an engine with no LP could not answer the perturbed exchanges at all. Retiring the capability half would mean a new LP-capable ENGINE, which widens what may be bound; it does not retire the rule |
| `certification.policy.sampleRate` lies in (0, 1], and is present **exactly when** `mode` is `sampled` | `schema.minimum` / `schema.maximum`, `solver.certification_sample_rate_required`, `solver.certification_sample_rate_not_applicable` | **semantic** | **SF0** | **never** | A rate outside (0, 1] is not a probability. A rate beside `always` or `terminal_only` is a number nothing will ever read, and `sampled` with no rate names no probability at all -- both are incomplete documents rather than withheld capabilities. This is the `run_spec.count_required` / `count_not_applicable` pairing rule, applied to the field that has the same shape |

### 2.5 What SF0 ACCEPTS

| Acceptance | Meaning | Landed |
|---|---|---|
| `certification.policy.mode: always` | **ACCEPTED and executed** -- semantics identical to the block being absent, which is today's E4 behavior. No runtime reader exists and none is added; the document now has a way to SAY what the runtime already does | **SF0** |

One warning, deliberately not an error: **`solver.certification_seed_unused`**,
for a `seed` written beside `mode: always`. Nothing samples under `always`, so
the seed is never consulted -- inert rather than unsound. It is the
`solver.guarantee_fallback_engine_unused` precedent (`we_campaign_schema.md`
s2.4) applied to the field with the same property, and it exists because saying
so beats silently discarding what the author wrote.

### 2.6 What SF0 RETIRES

**Nothing.** SF0 is a contract pass; it executes no capability and therefore
earns no retirement. Recorded explicitly because "a pass that retired nothing"
and "a pass that forgot to say what it retired" must not look the same in this
ledger -- the rule `we_campaign_schema.md` s2.5 states for W0 and s3 states
again for W5.

Every entry the Workbench & Engines campaign left in a terminal state stays
there. SF0 touches no WE-era inventory entry, no capability-expansion entry, and
no workbench entry.

---

### 2.7 WHAT SF1 ADDS

Pass SF1 is **THE MATHEMATICS AND THE PURE HELPERS**. Like SF0 it changes **no
runtime behavior**: it adds no runtime call site, no emission, no CSV
transition row, no results-envelope field, no DDS option pair or node attribute,
and **no lane**. What it adds is the arithmetic SF2 and SF3 will execute, landed
early and pinned by golden values, and the fixture those two passes will earn
their retirements on.

Recorded here rather than in section 1.1 because rule 1 of section 5 says a
later pass APPENDS a numbered subsection. Section 1.1's SF1 row still reads
*"its brief is not yet written"*; that row is the schedule as SF0 saw it and it
is left exactly as written.

#### 2.7.1 The fixture -- `tests/fixtures/pfe006/`

**`pfe006` now EXISTS.** SF0 recorded that it did not and that SF0 would not
create it; the pass that authors it is this one, and the pass that RUNS it is
SF2. Nothing in `tests/e2e/` names `pfe006`, no constellation is built for it,
and no assertion anywhere depends on it.

| | |
|---|---|
| Shape | flat, price-directed, one RMP (`1038`, `dip`) over two LP-relaxed leaf price subproblems (`10058`, `10048`, both `highs`) |
| Relaxation | every variable `real >= 0 <= 1`; both compiled models carry an EMPTY `MARKER/INTORG..INTEND` pair, so `getNumIntegers()` is 0 and the E3c dispatch takes the `solveLp()` arm -- which is what makes it cuopt-legal |
| Stored forms | ONE document, `Pf_e006.problem.json`, the BASE form: no `solver.speculation`, no `guarantee.certification`. It dry-runs green |
| Refused forms | the farm, debt, sampled and escalate variants are NOT stored. Their exact JSON and their exact refusals are in the fixture's `README.md`, so SF2 and SF3 reproduce them byte for byte from a temporary file |

**The oracles, blank until now, are now stated.** Both were derived twice, by
independent routes that had to agree:

| oracle | value | derivation one | derivation two |
|---|---|---|---|
| optimal objective **z\*** | **-61** | direct hand solution of the full undecomposed LP through its Lagrangian dual: `t* = 248` unique, `L(248) = 1 + 0 - 62` | the value the K = 1 Dantzig-Wolfe trace terminates at, at round 6 |
| baseline round count **R1** at K = 1 | **6** | the trace: round 1 is DIP's phase I, rounds 2-6 are phase II | -- |

`z*` is additionally confirmed by three vendored solvers on the hand-flattened
monolith (`clp` -61, `cbc` -61, `symphony` -61.0000000000), all reporting the
same fractional vertex `a3 = 1`, `b4 = 0.5`, `b5 = 0.5`; and `clp`'s optimal
reduced costs reproduce all ten of the trace's terminal folded-cost-minus-alpha
values.

**The pinned design values**, which are now part of the campaign's record:

| | |
|---|---|
| `epsilon` | 0.2 |
| `perturbation.seed` | 20260815 |
| `policy.seed` | 20260816 |
| `speculation.columns` K | 4 |
| `certification.policy.sampleRate` p | 0.5 |
| child module ids | 10058 (child A, the EARLY child), 10048 (child B, the LATE child) |
| round index | 1-based over DIP pricing rounds; round 1 is the phase-I round |
| coefficient index | the child's own compiled column order, which is `choices.data`'s order |

**The two properties the later passes were promised.** Child A's improving
columns are exhausted at the end of round 2, three rounds before convergence,
so it makes exactly THREE INTERIOR emptiness claims (rounds 3, 4, 5) plus a
terminal one -- which is what makes `terminal_only` and `sampled` differ from
`always` on this instance at all. And with the pinned seeds, K = 4 converges in
FIVE rounds where K = 1 takes six, because two of the three perturbed exchanges
of round 2 make a different extreme point of child B optimal.

#### 2.7.2 The two primitives

| file | what it defines | pinned by |
|---|---|---|
| `pf_SpeculationPrng.h` | **THE normative definition of both random streams.** SplitMix64 with the reference constants; the tuple mix with its two FIXED field orders; `pf_PerturbationDraw` in [-1, 1); `pf_CertificationDraw` in [0, 1); and `pf_PerturbationVector`, the per-coefficient stream | `tests/unit/pf_SpeculationPrng_Tests.cpp` |
| `pf_ColumnVerifier.h` | **THE master-side re-verification.** `pf_VerifyColumn` recomputes a proposed column's reduced cost against the round's TRUE vector and returns ADMIT, REJECT_NONIMPROVING, REJECT_COST_MISMATCH or REJECT_MALFORMED | `tests/unit/pf_ColumnVerifier_Tests.cpp` |

Both are header-only and std-types-only, both are callable from a DDS-free unit
target that links nothing, and **neither is called by anything in this tree
yet**. That is what makes SF1 a zero-behavior pass in the same sense SF0 was.

**The header SUPERSEDES the memo's prose on one point.**
`speculative_farming.md` s3 says the perturbation is drawn from a stream seeded
by "a documented mix"; the mix is now documented, byte for byte, in
`pf_SpeculationPrng.h`. The memo is updated to cite the header at SF2 -- SF1
does not own that file.

**Two additions beyond the letter of SF1's specification, declared rather than
slipped in**, in the shape SF0 used for its one extra warning code:

1. **`pf_PerturbationVector`**, the per-coefficient stream. It is required by a
   proof: a single scalar multiplier would scale every coefficient by the same
   strictly positive factor `(1 + epsilon*u)`, which cannot move a linear
   objective's minimizer over any feasible set, so every perturbed exchange
   would return the k = 1 column and `distinct` would be 1 forever. The memo's
   own words already say "a stream seeded by a mix" rather than a value.
2. **`REJECT_MALFORMED`**, a third verdict. A point whose index and value arrays
   differ in length, or that names an index outside the round's reduced-cost
   vector, is rejected rather than read. The verifier's whole purpose is to
   distrust the process that produced the column, and a verifier that could be
   made to index out of bounds by that very data would be the one component in
   the system defeated by its own subject. It is a distinct value for the same
   reason the other two rejections are distinct: a malformed reply and a
   non-improving one are different events and must not share a counter.

#### 2.7.3 The catalog entry

`tests/unit/pf_Catalog_Tests.cpp`'s `required[]` list gains
`pfe006/Pf_e006.problem.json`, attributed to SF1, and nothing else in that file
moves. This is the W1-follow-up-4 rule applied unchanged: the suite ingests
EVERY `*.problem.json` under `tests/fixtures/` and each known fixture is named,
so a glob that silently returned fewer fails loudly rather than passing
vacuously. One entry rather than five, because the four variant forms are
refused and are therefore not in the tree.

#### 2.7.4 What SF1 RETIRES

**Nothing.** SF1 executes no capability and therefore earns no retirement.
Entries **S1**, **S2** and **S3** all remain `withheld`, with their landing
pass, their retiring pass and their lanes exactly as section 2.3 records them.
The two semantic rules of section 2.4 and the acceptance of section 2.5 are
untouched.

Recorded explicitly for the reason section 2.6 gives: "a pass that retired
nothing" and "a pass that forgot to say what it retired" must not look the same
in this ledger. Section 3's schedule already predicted this -- "**SF1** |
nothing | ... A pass that builds the machinery and retires nothing is a
legitimate pass; W5 is the precedent" -- and SF1 is that pass, with the
qualification that it builds the MATHEMATICS the machinery will use rather than
the machinery itself.

---

### 2.8 WHAT SF2 RETIRES, AND WHAT IT ADDS

Pass SF2 is **THE COLUMN FARM**. It is the first pass of this campaign to change
runtime behavior, and the behavior it changes is reached only by a document
that asks for it.

#### 2.8.1 THE RETIREMENT

**Entry S1 is RETIRED at SF2, lane `pfe006-farm`.** Section 2.3's row has its
STATUS CELL changed and nothing else, per section 5 rule 2.

It was earned by THE STANDING ORDER and by nothing else, in this order:

1. **The lanes were authored first.** `pfe006-k1` (the baseline control) and
   `pfe006-farm` (the retirement lane) were written into
   `tests/e2e/run_engines.sh` with their own assert scripts before any codec byte
   moved.
2. **The refusal was OBSERVED blocking `pfe006-farm`**, on the session's own
   build with the codec at its pre-SF2 bytes: `pf_App` exit **4**, with
   `error [solver.speculation_not_executed]` on `/topology/nodes/child_a/...`
   **and** on `/topology/nodes/child_b/...`, carrying the message that names pass
   SF2 and lane `pfe006-farm` verbatim.
3. **Only then was the flip made**, inside the codec cage, as an ACCEPTANCE with
   attribution: the `report.error()` call in `pf_ProblemInput.cpp` is replaced by
   the carriage assignment, and the refusal it made is kept verbatim in the
   comment above it rather than deleted.
4. **Both lanes were re-run green, then three times each, byte-identical** under
   the campaign's standing normalization basis.

`pf_RefusalInventory_Engines_Tests.cpp`'s `inventorySpeculationFarm()` is
**FLIPPED, NOT DELETED**: it asserted one error with an exact code, pointer and
message, and it now asserts the identical document draws NO error, that neither
semantic rule fired on the way through, and that the block ARRIVES IN THE STRUCT
and survives canonicalization -- because "no error" alone would be satisfied by a
codec that silently dropped the block. The S1-era case in
`pf_ProblemInput_Tests.cpp` is flipped the same way and keeps its old assertions
verbatim in comment.

**S2 and S3 are UNTOUCHED and still `withheld`**, with their landing pass, their
retiring pass and their lanes exactly as section 2.3 records them. **The two
semantic rules of section 2.4 never retire and both still fire** -- a
`speculation` block is still refused at any role but `priceSubproblem`
(`solver.speculation_role_incompatible`) and under any engine without the lp
capability (`solver.speculation_lp_capability_required`), both pinned on both
branches. The acceptance of section 2.5 is untouched.

#### 2.8.2 THE CARRIAGE -- what section 2.2's no-carriage rule becomes

Section 2.2 said the two blocks land "in the SCHEMA and in the VALIDATOR, and
nowhere else", and gave the reason: *"Emission -- of canonical fields, of DDS
option pairs, of node attributes -- lands with each RETIRING pass, beside the
machinery that reads it. A field emitted before anything reads it is a shape no
test could hold to account."* SF2 is that retiring pass for `speculation`, so the
carriage lands with it and the rule is honored rather than broken.

| Addition | Where |
|---|---|
| `pf_SolverSpeculation` (`present`, `columns`, `epsilon`, `seed`) on `pf_SolverSpec` | `pf_ProblemInput.h` |
| parse-to-struct on the ACCEPTING path only, after both semantic rules pass | `pf_ProblemInput.cpp` |
| canonical emission, **only when present** | `pf_ProblemInput.cpp`, `solverToJson()` |
| `pf.solver.speculation.<subprobServiceId>.{columns,epsilon,seed,engine}` on the PARENT master module, **only when present** | `pf_ProblemGraph_Builder.cpp`, the boundary loop |

**The no-carriage rule still holds for every document that is not farming.** An
ABSENT block is not materialized, in the struct, in the canonical JSON or in the
attribute list, so every definition written before this pass canonicalizes to
exactly the bytes it always did and its `contentHash` has not moved. That was
measured rather than asserted: the 26-lane CPU matrix is byte-identical across
the pass on a build whose master binary changed.

**`certification` keeps its no-carriage status in full.** SF2 adds no struct
member, no emission and no attribute for it. It lands at SF3, beside the ledger
that reads it.

#### 2.8.3 THE TWO LANES

| Lane | Submits | Asserts |
|---|---|---|
| `pfe006-k1` | `Pf_e006.problem.json`, the BASE form | exit 0; status optimal; `z* = -61`; **R1 = 6** pricing rounds; and the DEFAULTS-OFF control -- zero farm stamps and zero farmed exchanges on a document with no speculation block |
| `pfe006-farm` | `Pf_e006_farm.problem.json`, NEW this pass | exit 0 where the same document once drew exit 4; `z* = -61`, the SAME optimum; **5 rounds against 6**; the farm stamps; `rejected_cost = 0` and `rejected_malformed = 0` on every stamp |

**Both of pass SF1's oracles are now confirmed by a running system.** `z* = -61`
and `R1 = 6` were derived on paper before any of the machinery that produces them
existed, and the baseline lane measures both exactly.

Neither lane joins `--lane all` this pass, so the inherited seven stay as they
are and the Phase C matrix can be compared byte for byte against its own
baseline.

#### 2.8.4 THE FARM DOCUMENT IS NOW STORED

`tests/fixtures/pfe006/Pf_e006_farm.problem.json` is added -- the base document
with `problem.id` changed and the section-7.1 speculation block on both children,
and nothing else. Section 2.7.1 recorded that the refused forms were NOT stored
because "storing them would put a document in the tree that no lane can submit
and that `pf_Catalog_Tests` would ingest as though it were usable". The farm form
is no longer refused and a lane now submits it, so both halves of that reason
have lapsed for this one variant. The three certification variants remain
refused, remain unstored, and land at SF3.

`pf_Catalog_Tests`'s `required[]` list is NOT edited: the existing `pfe006` entry
guards the directory, and the suite's glob sweeps the new document on its own.

#### 2.8.5 THE ONE FINDING SF3 MUST PIN -- ruling D5a

**The block's convexity dual `alpha` is neither a parameter of DIP's batch
pricing hook nor reachable from it in this build**, so the master-side admission
gate uses **0**, the conservative filter. The vendor header says the first half
in as many words ("That is also why no alpha is passed in"); the second half was
MEASURED -- the application never holds the `DecompAlgo` that calls it, because
the driver that constructs it is a free function in
`pf_RmpService_Solver_Manager.cpp`, and a first cut of this pass that reached for
the dual emitted `threshold=0` on every stamp because the pointer was null.

The consequence is stated rather than smoothed over: a gate at 0 declines two
farms on `pfe006` that a gate at `alpha` would have run, and the campaign plan's
pinned stamp table anticipated the `alpha` schedule at one round and the `0`
schedule at another -- **neither threshold reproduces that table exactly**. Both
farms the conservative gate declines are ones the plan's own analysis calls
provably inert, and the two numbers that carry meaning -- the objective and the
round count -- are exactly what the hand mathematics predicted.

`speculative_farming.md` section 9 carries the finding in full, with the hook's
declaration verbatim, both schedules side by side, and the two contained
non-vendor routes SF3 can take to reach the dual. **No vendor file was edited and
none will be** (plan D5a/G3).

#### 2.8.6 The two schema corrections SF2 was pre-authorized to make

`pf_problem_input.schema.json`'s `$defs/solver` and `$defs/solverGuarantee`
descriptions each carried a sentence saying the guarantee refusal "retires in
pass E4" -- written before E4 landed and stale ever since. Each is corrected,
minimally and with the correcting pass named in the text, to say it RETIRED AT
E4. No other description byte moved.

**One sentence in `$defs/solverSpeculation` is now stale in the same way** and is
NOT corrected here, because this pass's ownership admits only the two E4
sentences: it still says a legal `speculation` block "is refused at submit by the
compatibility ratchet as `solver.speculation_not_executed`, and that refusal
retires in pass SF2, lane `pfe006-farm`". It has been retired. Recorded as a
follow-up rather than fixed outside the cage.

*(Pass SF3 held that pre-authorized correction and made it. See section 2.9.)*

---

### 2.9 WHAT SF3 RETIRES, AND WHAT IT ADDS

*Added by pass SF3, 2026-08-15.*

**Entries S2 and S3 are RETIRED at SF3.** Section 2.3's two rows have their
status cells changed and nothing else, per section 5's addendum-rows convention:

* **S2** -> `RETIRED at SF3 -- lane pfe006-debt`
* **S3** -> `RETIRED at SF3 -- lanes pfe006-sampled, pfe006-escalate`

**BOTH WERE EARNED IN THE ORDER THE STANDING ORDER SPECIFIES.** The three lanes
and their three assert scripts were authored and the three variant documents
stored FIRST; the codec cage was then reverted to HEAD bytes
(`git stash push -- pf_ProblemInput.h pf_ProblemInput.cpp
pf_problem_input.schema.json pf_ProblemGraph_Builder.cpp`), the tree rebuilt, and
both lanes run. Both were refused at submit with `pf_App` exit **4**, on BOTH
children, with the messages that name pass SF3 and their own lanes -- observed in
that session and quoted verbatim in `~/pf_run_reports/sf_pass3_*.md`. Only then
was the flip made, as an acceptance with the old refusal kept VERBATIM in the
comment above it; and all three lanes were then run green three times each,
byte-identically under the standing basis.

**WHAT THE RETIREMENT MADE TRUE.** Each refusal asserted a fact about this
runtime, and both facts are now false:

* *"there is no proof-debt ledger and no candidate-terminal interception to
  settle a deferred claim at"* -- there is now. The master adjudicates every
  block's k = 1 reply against the block's convexity dual with DIP's own
  inequality, keeps the ledger per block per round, and refuses to return empty
  to DIP while any claim in the round is unproven-uncertified.
* *"no audit-failure escalation to make a sampled policy safe"* -- there is now.
  A rider that finds an improving column where the claim said there was none is
  an AUDIT FAILURE: the column enters `varsPerBlock` through the existing
  builder, and the run's remainder moves to rider-on-every-claim with no further
  draws.

**MODE `always` IS UNAFFECTED, and its acceptance pin is re-asserted untouched.**
SF0 accepted `always` on the grounds that it is semantically identical to the
block being absent, and pinned that identity in BYTES.
`certificationAlwaysIsAccepted()` is byte-unmodified by this pass and still
passes: a document carrying `mode: always` canonicalizes to the identical bytes
and the identical `contentHash` as the same document without the block. **That
pin is what decides the emission rule**: the certification block is emitted
canonically, and stamped as an attribute, only when the document carried one
**and the mode is not `always`** -- because a run that behaved differently from
the canonical document representing it would break the pin.

**THE TWO SEMANTIC RULES ARE UNTOUCHED AND STILL FIRE.** `sampled` with no rate
and a rate beside a non-sampling mode are section 2.4 rules that never retire;
both are re-run byte-unmodified and both still refuse.

**WHAT SF3 ADDS.**

| Added | Where |
|---|---|
| `pf_SolverCertification` carriage struct, and the member on `pf_SolverGuarantee` | `pf_ProblemInput.h` |
| Parse-to-struct on the ACCEPTING PATH ONLY, plus canonical emission under the guarantee's rule narrowed by the `always` pin | `pf_ProblemInput.cpp` |
| The policy trio `pf.solver.guarantee.certification.<subprobServiceId>.{mode,sampleRate,seed}` on the MASTER module, and the MODE alone on the CHILD module | `pf_ProblemGraph_Builder.cpp` |
| The alpha capture (`getDualForGenerateVars` override), the adjudication, the ledger, the draws, the riders, the interception, escalation and the settlement stamp | `pf_DecompApp.h/.cpp` |
| Mode suppression, the proof token on the reply, rider-forced certification, and `PF_PRICING_FORCE_FALSE_EMPTY` | `pf_SubprobService_Solver_Manager.cpp` |
| `pfCmd_ns::cmd_CERTIFY = 27` | `pf_Globals.h` |
| Three stored documents and three lanes | `tests/fixtures/pfe006/`, `tests/e2e/` |

**THE PRE-AUTHORIZED CORRECTIONS SF2 LEFT AS FOLLOW-UPS ARE BOTH MADE.** The
`$defs/solverSpeculation` stale sentence now records that
`solver.speculation_not_executed` RETIRED AT SF2 rather than promising a
retirement that has already happened; and the farm document's inherited "BASE
form" description, false of that file since SF2 stored it, is corrected in
`Pf_e006_farm.problem.json` and in the fixture README in one attributed motion.

---

### 2.10 WHAT SF4 RECORDS, AND WHAT IT RETIRES

*Added by pass SF4, 2026-08-15, the campaign close.*

**SF4 RETIRES NOTHING, and that is by design rather than by omission.** The
ratchet's story was already told: S1 at SF2, S2 and S3 at SF3, each by a green
lane and each FLIPPED rather than deleted. Section 2.3's three status cells are
**byte-untouched by this pass**, both never-retiring semantic rules of section
2.4 stand unchanged, and section 2.5's acceptance and warning stand with them.
This is recorded explicitly for the reason section 2.6 states for SF0: "a pass
that retired nothing" and "a pass that forgot to say what it retired" must not
look the same in this ledger.

**SF4 EDITS NO SOURCE FILE.** No `.cpp`, no `.h`, no `.idl`, no
`pf_problem_input.schema.json`, no `CMakeLists.txt`. It relinks nothing, adds no
ctest target, and adds no CSV transition row -- the 76-row table is unmoved for
the fifth consecutive pass.

**WHAT SF4 ADDS.**

| Added | Where |
|---|---|
| `Pf_e006_farm_cuopt.problem.json` and `Pf_e006_debt_cuopt.problem.json` -- each derived from its corrected parent by EXACTLY THREE changes: `problem.id`, both children's `solver.engine` (`highs` -> `cuopt`), and the description's first sentence | `tests/fixtures/pfe006/` |
| The two GATED lanes `pfe006-farm-cuopt` and `pfe006-debt-cuopt`, plus their assert scripts. Neither joins `--lane all`; both gate on `PF_E2E_CUOPT=1` and print `SKIPPED (gated)` with exit 0 without it | `tests/e2e/` |
| The campaign close memo | [`sf_campaign_close.md`](sf_campaign_close.md) |
| The SF4 as-built addendum, section 10 | `tests/fixtures/pfe006/README.md` |

**THE PRE-AUTHORIZED CORRECTION SF3 LEFT AS A FOLLOW-UP IS MADE.** SF3's
Deviation 7 and Follow-up 1 recorded that `Pf_e006_debt.problem.json`,
`Pf_e006_sampled.problem.json` and `Pf_e006_escalate.problem.json` had each
inherited the base document's "BASE form" description, false of all three, and
that SF3's grant covered the FARM document only. All three are corrected here in
one attributed motion, each description now stating which blocks its own file
carries with their pinned values, which ratchet entry refused it, and which lane
executes it. The three stored documents are consequently **no longer
byte-for-byte their README section 7 variants**, each differing in exactly one
description string and nothing else -- recorded in the fixture README's section
10.1 rather than left implicit, and PROVED runtime-invisible by the three SF3
lanes reproducing their SF3 shas byte for byte across the correction.

**THE MEASUREMENT THE CLOSE EXISTS FOR.** Every proof-debt lane before SF4
carries `PF_PRICING_FORCE_UNPROVEN=1`, because `highs` answers
`caps().proofStatuses` TRUE and would otherwise prove every claim for itself. So
SF3 proved the MECHANISM and SIMULATED its premise. `cuopt` answers
`caps().proofStatuses` FALSE, so lane `pfe006-debt-cuopt` runs the same policy
with **no test hook set and none permitted** -- and produced the settlement
`claims=5; certified_inline=0; skipped=5; certified_at_terminal=2;
audit_failures=0; escalated=0; residual_debt=3;
residual=10058@3,10058@4,10058@5`, which is byte-for-byte the settlement
`pfe006-debt` produces on `highs` under the hook. **The hook was a faithful
simulation, and the first engine with the property for real agrees with it
exactly.** Both twins assert theorems and tolerances only and compare no value
against a CPU table; everything else they RECORD.

---

## 3. THE RETIREMENT SCHEDULE THIS CAMPAIGN IS WORKING TOWARD

Each row is a promise made by a refusal message, and the pass named is the one
whose green lane must earn it.

| Pass | Retires | What it has to build |
|---|---|---|
| **SF1** | nothing | the master-driven K-exchange loop over the existing `REDUCED_COSTS` / `SUBPROB_SOLUTION` topics, the SplitMix64 perturbation seeded only by document-carried values, the (support, values) distinctness hash, and the master-side re-verification against the round's TRUE vector -- `speculative_farming.md` s2 and s3. A pass that builds the machinery and retires nothing is a legitimate pass; W5 is the precedent |
| **SF2** | **S1** | the farm executing end to end at a `priceSubproblem` under an lp-capable engine, with the farm stamp of `speculative_farming.md` s6 and `rejected_cost = 0` measured rather than assumed. Lane `pfe006-farm` |
| **SF3** | **S2, S3** | the three policy modes, the master-side debt ledger, CANDIDATE-TERMINAL INTERCEPTION and the terminal invariant, audit failure and run-remainder escalation, the settlement stamp, and the `PF_PRICING_FORCE_FALSE_EMPTY` hook -- which is what makes the escalation path reachable without waiting for an engine to be wrong. Lanes `pfe006-debt`, `pfe006-sampled`, `pfe006-escalate` |
| **SF4** | nothing | the campaign close |

**Neither retirement may be claimed by prose.** Each is FLIPPED in
`pf_RefusalInventory_Engines_Tests.cpp` -- the refusal case becomes an
acceptance case in the same file, never a deletion -- so the retirement is
proved rather than merely no longer contradicted.

---

## 4. FREEZE

`we_campaign_schema.md` s4 and `workbench_contract.md` s4 stand: **the schema,
the codec and the results-envelope types are closed to SHAPE changes except by
an explicit ruling that names the memo.** SF0 is such a ruling, and it is a
narrow one:

| File | What SF0 changed | Under |
|---|---|---|
| `pf_problem_input.schema.json` | the two additive field blocks of s2.1 | caged codec-surface edit #1 |
| `pf_ProblemInput.cpp` | the semantic rules of s2.4 and the ratchet refusals of s2.3 for the new fields ONLY | caged codec-surface edit #2, the W0 Follow-up 5 mechanism |

**`pf_ProblemInput.h` and `pf_Results_Types.h/.cpp` are UNTOUCHED**, which is
the no-carriage rule of s2.2 seen from the freeze's side: a pass that added a
struct member would have been changing the shape both later passes build
against, before either had measured what it needs.

---

## 5. THE ADDENDUM-ROWS CONVENTION

**Later passes APPEND. They do not rewrite.**

This is the convention `we_campaign_schema.md` established across its own
campaign (sections 2.4a, 2.4b and 2.4c are the E2, E3 and E3b/E3c/E3d addenda,
each added beneath the W0 tables rather than merged into them), and it is
adopted here without change.

**The rules, stated so a later pass has no room to interpret them:**

1. **A new pass adds a NUMBERED SUBSECTION** under section 2, stemmed by its
   pass name -- `2.7 WHAT SF1 ADDS`, `2.8 WHAT SF2 RETIRES`, and so on -- rather
   than editing section 2's tables.
2. **A retirement is recorded by changing the STATUS CELL of the existing row
   and nothing else.** `withheld` becomes `RETIRED at SF2 -- lane pfe006-farm`.
   The entry, the code, the kind, the landing pass and the retiring pass are the
   historical record and stay exactly as written.
3. **A row is never deleted**, and neither is a section. A rule that turned out
   to be wrong is CORRECTED BY A NEW ROW that says so and cites the measurement,
   in the shape `engines_close.md` s4.1 uses for its own three amendments.
4. **A correction to an earlier pass's TEXT is an amendment paragraph beneath
   that text**, marked with the pass making it and the date, leaving the
   original standing. The M1 close's two corrections to its own mission's
   premises are the worked example.
5. **The campaign header (section 1) is the one part later passes MAY revise in
   place**, and only to fill in a planned pass's contents once its brief exists
   -- because a schedule that cannot be updated stops being a schedule. Anything
   already marked LANDED or RETIRED is not schedule.

**Why append-only, in one sentence:** a ledger that can be rewritten records
what the campaign currently believes, and the whole value of this file is that
it records what the campaign PROMISED.

---

## 6. FINAL

**THIS LEDGER IS FINAL AS OF PASS SF4, 2026-08-15.** Every entry it opened is in
a terminal state: S1, S2 and S3 are RETIRED, each by a named green lane; both
semantic rules of section 2.4 are STANDING and never retire; section 2.5's
acceptance and warning stand. Section 1.1's State column is complete for all
five passes, which is the one revision the close is authorized to make in place
(section 5 rule 5) and which finishes a table that per-pass edits deliberately
left alone.

The campaign's closing record is [`sf_campaign_close.md`](sf_campaign_close.md),
which carries what executes with the lane that proves it, what is NOT proven,
the reconciled inventory and the open ledger handed on.

**The campaign closes under the tag `sf-complete-v1`, PENDING THE HUMAN
CEREMONY.** No pass of this campaign applies it, exactly as no pass of the
Workbench & Engines campaign applied `we-complete-v1`; the tag is applied to the
merged base by the ceremony that accepts the close.

Later work opens its own ledger. This file, like
[`we_campaign_schema.md`](we_campaign_schema.md) and
[`capability_expansion_schema.md`](capability_expansion_schema.md) before it, is
now closed to edits.
