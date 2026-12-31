# Speculative farming and proof debt

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The design memo for the SF campaign. It states what speculative farming IS,
what it deliberately is NOT, the execution shape v1 will take, and the proof
obligations that shape carries. Nothing described here executes at pass SF0:
this pass lands the CONTRACT -- two schema blocks, their semantic rules, and
three ratchet refusals -- and every executable form named below is refused at
submit by an entry that names the pass which retires it.

The ledger is [`sf_campaign_schema.md`](sf_campaign_schema.md). The engine
seam this memo builds on is [`engine_seam.md`](engine_seam.md); the guarantee
machinery it extends is [`engine_roles_guarantees.md`](engine_roles_guarantees.md);
the campaign it succeeds closed in [`we_campaign_close.md`](we_campaign_close.md).

---

## 1. SYNTHESIS -- the division of epistemic labor

Dantzig-Wolfe column generation asks a subproblem two questions in one call,
and they have wildly different costs.

The first is **"here is a column"**. A column is a proposal, and a proposal is
cheap to VERIFY: given the round's reduced-cost vector, computing a candidate's
reduced cost is a dot product. The master does not have to trust the child's
arithmetic, its solver, its version, or its hardware. It can check.

The second is **"there is no improving column"**. That is the negative claim,
and nothing about it is cheap. It cannot be verified by inspection, because
there is no artifact to inspect. It is the claim that terminates the pricing
loop, and the ONLY claim in the exchange whose falsity changes the answer: a
false positive on the negative claim ends column generation early and the
master declares an optimum that is not one.

**The division of epistemic labor follows directly.** An inexact engine --
first-order, GPU-resident, heuristic, time-limited -- is very good at producing
candidate columns quickly and in quantity, and is not entitled to make the
negative claim at all. An exact engine is slow at producing columns in quantity
and is the only thing in the system that can certify emptiness. So:

> **Inexact engines FARM. Exact engines CERTIFY. Certification is BUDGETED and
> AUDITED rather than uniform.**

Farming means proposing k >= 2 candidate columns per block per round instead of
one, from perturbed views of the same reduced-cost vector, and letting the
master keep the distinct ones. Certification means that the claim "no improving
column exists" is discharged by an engine entitled to make it, and that every
certification NOT performed is a recorded debt rather than an omission.

**The companion formulations, stated so the vocabulary is fixed.**

* **cuOpt pricing / CPU certification.** The concrete v1 pairing this runtime
  already has the parts for: cuopt at a `priceSubproblem` proposing columns
  (its `caps().proofStatuses` is FALSE, which is exactly the honest reason it
  may not close the loop), and symphony or clp or highs certifying the
  emptiness claims. E4 built the referral; E3d gave symphony a real
  `solveLp()`; the M1 close measured the whole path green on real hardware --
  four rounds referred `cuopt -> symphony`, four certifying solves, symphony
  never in the candidate role.
* **Proof debt.** Certify only the claims that matter, and record the ones you
  skipped. A skipped certification is a DEBT: it is carried, counted, reported,
  and settled before the run terminates. It is never a silent omission, and no
  policy in the vocabulary can make it one.

**What this buys, stated without inflation.** Farming buys COLUMNS PER ROUND,
which is what shortens a column-generation run when the pricing call is the
bottleneck and the master is not. Proof debt buys CERTIFICATION CALLS NOT MADE,
which is what removes an exact solve from the inner loop of a run whose engine
cannot certify. Neither buys a better bound, a tighter formulation, or a
different answer. **The answer is identical**; only the path to it and the cost
of the path change. Any measurement that shows otherwise is a defect.

---

## 2. VERIFICATION ASYMMETRY -- what "speculative" is allowed to mean

**"Speculative" describes the GENERATOR, never the DATA.** This is the
load-bearing sentence of the whole design and every rule below is a consequence
of it.

A speculative column is a column produced by a process the master does not
trust: a perturbed reduced-cost vector, an inexact solve, a heuristic, a device
whose arithmetic has never been measured against this problem class. What makes
it admissible is not that the process is trustworthy. It is that **the column
is re-verified master-side against the round's TRUE reduced-cost vector before
a `DecompVar` is ever built.**

The verification is the same arithmetic DIP's own pricing acceptance test
performs, on the same true vector the round published at exchange k = 1, over
the column's own support. It is not a sample, not an estimate, and not
conditional on the perturbation used to generate the candidate. A candidate
that fails it never becomes a variable.

**Two rejection reasons, counted separately, NEVER conflated:**

| Counter | Means | Expected value |
|---|---|---|
| `rejected_nonimproving` | the candidate is a real, feasible column of the block, and its reduced cost against the TRUE vector does not improve | **benign and expected.** A perturbed view found a vertex the true view does not want. This is the normal cost of farming and it is counted, not hidden |
| `rejected_cost` | the candidate's reduced cost as the CHILD reported it disagrees with the master's recomputation against the true vector | **must be 0 in-system.** A nonzero value is a defect in transport, in indexing, or in an engine's arithmetic -- not a fact about the problem |

Collapsing the two would be the single most damaging simplification available
here: a farm whose engine has an indexing bug would report a plausible-looking
rejection rate and nothing would ever fail. So the two are separate fields of
the farm stamp (section 6), and `rejected_cost > 0` is an alarm rather than a
statistic.

**What the alarm can compare in this build.** `SUBPROB_SOLUTION` carries a point and
no reduced cost of the child's own, so the master has no child's figure to hold
its recomputation against: the verifier is called without a claim, and
`rejected_cost` reads 0 whatever the child computed. The counter is kept, and
separate, for the reply that will carry a claim; until then a zero here is not
evidence that a child's arithmetic agrees with the master's.

**The k = 1 column flows the frozen path.** Exchange k = 1 is the true vector,
its reply is the column the child would have produced with no farm configured,
and it enters DIP through exactly the code path it enters today. Farming adds
candidates BESIDE it; it never replaces, re-orders or re-verifies the one column
this system has always built. That is what makes "farming off" and "farming on
with everything rejected" produce byte-identical runs, and it is why the
defaults-off proof in section 3 is structural rather than empirical.

**THE FAIL-SAFE DEFAULT IS STRUCTURAL, and this paragraph records it (FR1).**
The asymmetry above has a second, quieter expression down in the engine seam.
`struct pf_EngineCaps` declares `bool proofStatuses   = false;`
(`pf_SolverEngine.h:154`), so an adapter that answers the capability question
by saying NOTHING AT ALL is read as answering NO. Every engine this build
carries states the bit deliberately -- `pf_Engine_Cbc.cpp:60`,
`pf_Engine_Clp.cpp:142`, `pf_Engine_Symphony.cpp:69` and
`pf_Engine_Highs.cpp:275` set it TRUE, `pf_Engine_CuOpt.cpp:318` sets it FALSE
-- so the default protects nobody who exists today. It protects the adapter
NOBODY HAS WRITTEN YET: a new engine wired in by someone who never read this
memo is untrusted by construction, and stays untrusted until its author makes
a positive claim in its own source.

What that buys is exactly the guarantee section 5 depends on.
`pf_EngineSolveIsProven()` reads that one bit AND the solve's own status and
nothing else (`caps.proofStatuses && status == Optimal`,
`pf_SolverEngine.cpp:177`), so an unvouched engine's report of an empty block is
never stamped `proven`. It becomes PROOF DEBT -- ledgered, and settled by a
certifying solve -- rather than a silent claim of convergence taken on the word
of a process the master has no reason to trust. The fail-safe direction is
therefore the same one section 2 opens with: the burden of proof sits on the
generator, and silence is not evidence.

It is also the smallest concrete instance of a larger object. The capability
snapshot is a SOLVER CAPABILITY DESCRIPTOR -- a machine-readable statement of
what a solver can be trusted to have ESTABLISHED, carried with the solver
rather than assumed by its caller -- which is what the KB's SAL generalizes.
`proofStatuses` is one boolean of that descriptor and the first one this system
reads in anger; the rule that a missing entry reads as the UNTRUSTING value is
the descriptor's first invariant, and it is structural here rather than
conventional precisely so that the generalization inherits it.

---

## 3. THE V1 EXECUTION SHAPE -- the farm is MASTER-DRIVEN

**K sequential batch exchanges per DIP round, over the machinery that already
exists.** One round of pricing today is one `REDUCED_COSTS` publication to every
block followed by one `SUBPROB_SOLUTION` reply from each. A round with a farm of
K is K such exchanges, issued in order by the master, over the SAME topics, the
SAME correlation keys and the SAME batch-publish-then-wait discipline
`dip_batch_pricing_memo.md` records.

```
  round r:
    exchange k=1   TRUE vector          -> every participating block
                                        <- one column each, or EMPTY
                   (the ONLY exchange that carries an emptiness CLAIM)

    exchange k=2   perturbed vector(k)  -> only the blocks that answered k=1
    ...                                    with an IMPROVING column
    exchange k=K   perturbed vector(K)  <- one column each, or nothing

    master: union of DISTINCT columns -> DIP
```

**Exchange k = 1 is byte-identical to today.** Same vector, same publication,
same reply handling, same stamp. A binding with no `solver.speculation` block
issues exchange k = 1 and stops, which is the current behavior reached by the
current code -- not a reimplementation of it.

**Only exchange k = 1 carries an emptiness claim.** A block whose k = 1 reply is
empty has made the negative claim for this round and **exits the round's farm
immediately**: there is nothing to perturb around and no proposal a perturbation
could legitimately produce. Perturbing after an empty answer would be asking a
child to look harder after it has already said there is nothing, which turns a
claim into a suggestion.

**Exchanges k = 2..K go only to blocks that returned an IMPROVING column at
k = 1.** Each such block gets a perturbation of ITS OWN k = 1 vector. Every
coefficient is scaled:

```
  c'_i = c_i * (1 + epsilon * u_i)        u_i uniform in [-1, 1]
```

with `u_i` drawn from the SplitMix64 stream **`pf_SpeculationPrng.h` defines**.
That header is the NORMATIVE definition -- the constants, the shifts, the tuple
mix, the field order and the per-coefficient read order are all fixed there, and
`pf_SpeculationPrng_Tests` pins them against an independent re-implementation.
This memo describes the stream; the header IS the stream, and where the two ever
differ the header wins.

> *Amended by pass SF2, 2026-08-15.* SF0 wrote "a documented mix" because
> nothing documented it yet. SF1 documented it byte for byte in
> `pf_SpeculationPrng.h` and declared one addition beyond the letter of its own
> specification -- `pf_PerturbationVector`, the PER-COEFFICIENT stream -- with
> the proof that forced it: a single scalar `u` would scale every coefficient by
> the same strictly positive `(1 + epsilon*u)`, which cannot move a linear
> objective's minimizer over any feasible set, so every perturbed exchange would
> return the k = 1 column and `distinct` would be 1 forever. The sentence below
> already said "a stream SEEDED BY a mix" rather than "a value", so the header
> is the reading this memo always had.

Four inputs, all document-carried or structurally determined:

* `perturbation.seed` -- from the document (default 0);
* `subproblemId` -- so two blocks do not receive the same perturbation of
  different vectors;
* `roundIndex` -- so round r+1 does not repeat round r's exploration;
* `k` -- so the K-1 perturbed exchanges of one round differ from each other.

**Determinism, stated as a rule rather than a hope: ALL SEEDS ARE
DOCUMENT-CARRIED, AND NO `runId` ENTERS ANY PRNG.** A `runId` is minted per run
and would make two runs of one document take different paths through the search
-- which is exactly the property that makes a defect unreproducible. Wall-clock
time, process ids, addresses and thread ids are excluded for the same reason.
Two runs of one document with one seed farm identically.

**The master keeps the union of DISTINCT columns.** Distinctness is decided on
(support, values) -- a hash of the column's nonzero index set and its
coefficients -- and the k = 1 column is ALWAYS kept, so a farm whose every
perturbation reproduces the k = 1 vertex degenerates exactly to today's run plus
some wasted solves, rather than to a different run.

**Empty replies from a PERTURBED exchange are non-proposals.** They are not
claims, they are not debt, and they are not recorded as emptiness: they mean
"this perturbed view offered nothing", which says nothing about the true view.
Only exchange k = 1 speaks about the true vector, because only exchange k = 1
carried it.

**Why master-driven, and not child-driven.** Section 4.

### 3.1 AS BUILT AT SF2 -- the exchange shape that actually executes

*Added by pass SF2, 2026-08-15. Everything above this line is the design as SF0
stated it; everything in this subsection is what pass SF2 built and measured.*

**Where the loop lives.** Inside `pf_DecompApp::solveRelaxedAll()` -- DIP's batch
pricing pre-hook -- AFTER the round's k = 1 exchange has been published,
collected and built by the existing path, and BEFORE the round's single terminal
state-machine transition. Nothing above it moved: exchange k = 1 is the same
vector, the same publication, the same reply handling, the same
`buildVarForBlock()` call and the same column it has always been, and the frozen
pricing arithmetic (`pf_DecompApp.cpp`'s reduced/original-cost accumulation and
its `DecompVar` construction) is CALLED rather than copied or modified. The diff
that landed the loop is 671 insertions and 0 deletions.

**The structural guard.** Each block's farm configuration reaches the master as
`pf.solver.speculation.<subprobServiceId>.*` attributes on the master module
(section 3.2). They are read once per round into a map, and on every document
that carries no `solver.speculation` that map is EMPTY. Empty is tested at
exactly two places -- the k = 1 collect loop does not copy a reply, and the
exchange loop is not entered -- so a non-farming round executes the instruction
stream it executed before SF2 plus one lookup that finds nothing. Nothing new
reaches stdout or stderr. This was measured, not argued: the 26-lane CPU matrix
is byte-identical across the pass on a build whose master binary changed, and
lane `pfe006-k1` asserts zero farm stamps and zero farmed exchanges directly.

**iterCount.** Every exchange is a FRESH LEGAL exchange.
`buildReducedCostsForBlock()` advances the RMP-to-subprob iteration counter on
every call, so exchange k carries a strictly greater `iterCount` than exchange
k-1 and the child's monotonic stale-price guard has nothing to drop. The reply
table is re-armed per block per k with the new expectation before the publish,
exactly as the k = 1 exchange arms before its own. The SOLVER STATE MACHINE is
not touched: the round raised `ev_generated_reduced_costs` once and raises one
terminal event, both decided by the k = 1 exchange alone, which is what makes K
exchanges ONE round rather than K rounds. Lane `pfe006-farm` asserts zero
`state.command_rejected` records on any stream.

**roundIndex.** It is `m_BatchRound`, the master's own pricing-round ordinal,
1-based, and it maps EXACTLY onto the fixture's trace numbering: round 1 is
DIP's phase-I round. The mapping was verified by code reading before it was
used -- `m_BatchRound++` sits after every decline path in `solveRelaxedAll()`
and before anything is published, and DIP's initialization solves route the
PER-BLOCK path (`DecompAlgo::generateInitVars()` calls `solveRelaxed()`, never
`solveRelaxedAll()`), so no initialization solve can consume a round number --
and then confirmed by measurement: lane `pfe006-k1` observes exactly 6 distinct
round values, which is pass SF1's hand-derived R1.

**The perturbation's index order, pinned.** `u[i]` multiplies the i-th entry of
the block's `m_RedCostX_idx` vector -- the block's compiled `.tbl` MODEL-COLUMN
order -- and NOT the i-th PUBLISHED entry. The two differ exactly when a folded
cost is zero, because the publish rule drops zeros, and that happens on this
system's own farm fixture at its terminal round. **The perturbation precedes the
filter:** every model column is scaled, and the existing nonzero-publish rule is
then applied to the PERTURBED values. This settles SF1's Follow-up 2.

**The union and the gate.** Returned points are deduped across k = 1..K on a
textual (support, values) key built over the support sorted by index with each
value at 17 significant digits; the k = 1 point is always kept and always flows
the frozen path. Every k >= 2 survivor is re-verified by `pf_VerifyColumn`
against the round's TRUE dense vector -- never the perturbed one that produced
it -- before a `DecompVar` is built, and DIP's own untouched acceptance test
remains the final arbiter of what enters the RMP. The threshold is section 3.3.

### 3.2 HOW THE VALUES REACH THE MASTER

A farm is DECLARED on the child's `priceSubproblem` binding and EXECUTED by the
parent, because `SUBPROB_SOLUTION` carries one column per reply and
`Messenger.idl` is byte-frozen for every live struct (the legacy HEADLIGHT_MODULE and NODES_MODULE were removed by DEAD-2) (section 4). The master holds only its children's
IDs -- it never receives their modules -- so the values travel as attributes on
the MASTER's module, stamped by `pf_ProblemGraph_Builder`'s boundary loop, which
is the one place in the builder where the master module and the child's binding
are both in scope:

```
  pf.solver.speculation.<subprobServiceId>.columns   K
  pf.solver.speculation.<subprobServiceId>.epsilon   at 17 significant digits
  pf.solver.speculation.<subprobServiceId>.seed      the document-carried seed
  pf.solver.speculation.<subprobServiceId>.engine    the engine the CHILD binds
```

This is the mechanism `solver.guarantee` already uses -- a `pf.solver.*`
attribute, stamped by the builder, carried by the wholesale attribute copy in
`pf_OpService_OverallProblem_Listener`, read back out of `getAttributes()` at the
service that needs it -- applied to a block whose reader is the parent. It is
stamped ONLY when the document carried a block, so a binding that asks for no
farm carries no attribute and every pre-SF2 document projects to exactly the
attributes it always did.

The `engine` field is carried because the master's stamp names the engine that
produced the candidates and `SUBPROB_SOLUTION` has no engine field to read it
from. It is the DOCUMENT-BOUND engine; the child's own `pf_LogEngineSolve` record
remains the runtime evidence of what actually solved.

### 3.3 THE GATE THRESHOLD AS BUILT -- see sections 9 and 9.7

The gate admits a candidate iff its recomputed reduced cost is below
`threshold - tolerance`. `tolerance` is DIP's own `RedCostEpsilon` (0.0001), read
from `DecompApp::m_param` rather than re-typed. `threshold` is **`alpha_b`, the
block's own convexity dual**, as of pass FR4.

It was **0**, the conservative filter, from SF2 through FR3b; section 9 records
the measurement that decided it and section 9.7 records the pass that lifted it.
A block whose `alpha_b` cannot be read still falls back to 0 rather than gating
on a guessed dual, which on this tree is reached only if the capture did not
fire at all.

**`K_effective` is the honest count.** A round in which two of five blocks
answered k = 1 empty runs its perturbed exchanges against three blocks, and the
farm stamp records both K (asked) and `K_effective` (actually exchanged), so a
reading of the log cannot overstate what the farm did.

---

## 4. WIRE HONESTY -- what may ride the existing wire, and why

**`Messenger.idl` is BYTE-FROZEN** for every live struct (the legacy HEADLIGHT_MODULE and NODES_MODULE were removed by DEAD-2). It has been frozen for the whole of the
previous campaign and this campaign does not unfreeze it. Every mechanism below
is therefore stated in terms of fields that already exist, and where a field
does not exist the design gives up the feature rather than the freeze.

**SUBPROB_SOLUTION carries ONE column per reply.** Its payload is a single
`variables costs` structure, and there is no repetition of it and no sequence to
grow. **That is WHY the farm is master-driven.** A child-side farm -- solve K
perturbed instances locally and reply once with K columns -- is the obviously
cheaper shape in wall-clock terms, and it is not available without an IDL
change. The master-driven shape costs K round trips and buys the freeze; the
child-side shape is on the roadmap (section 7) as an IDL-era item, named
honestly as such rather than described as if it were the plan.

**The uncertified marker rides the reply's existing `retCode` string field.**
`SUBPROB_SOLUTION` carries `retCode { unsigned long long id; string value; }`,
and `value` is a string whose vocabulary is defined by the framework rather than
by the IDL. Adding a token to that vocabulary is **additive vocabulary on an
existing field**, not a wire change: no struct grows, no type support is
regenerated, and a peer that does not know the token reads a string it does not
recognize -- exactly as it would for any other value.

**The certify rider rides the exchange's existing `commands` field.** Both
`REDUCED_COSTS` and `SUBPROB_SOLUTION` carry `PF_COMMANDS commands`, a sequence
of `pf_Command { long command; commandOptions options; }`. A certification
request from the master to a specific block at a specific exchange is an
additive COMMAND in that sequence. This is the same mechanism the control plane
already uses to carry a directive alongside a data publication.

**The identical-vector rule, recorded as the fallback.** If a build cannot carry
the rider -- an older peer, a command vocabulary mismatch -- the master can
still force a certification by RE-ISSUING THE SAME TRUE VECTOR to the block
whose claim is uncertified. The child cannot distinguish it from a fresh round
and will answer it on its merits; the master, which knows it sent an identical
vector, reads the answer as a certification. It costs one extra exchange and
carries no new vocabulary at all. It is recorded here because a mechanism with
no fallback is a mechanism that will one day be met by a peer that does not
speak it.

**Neither is an IDL change, and the precedent is in the file.** `Messenger.idl`
already records the ruling that the resource-directed pair carries its semantic
payload as JSON in `payloadJson` "for the same reason OVERALL_RESULTS carries
its envelope that way: the cut algebra can grow a field without an IDL change
and without regenerating type support". Additive vocabulary inside an existing
string, and additive commands inside an existing command sequence, are the same
ruling applied to the same file.

---

### 4.1 THE TOKEN REGISTRY -- RESERVED at SF2, **IMPLEMENTED at SF3**

*Added by pass SF2, 2026-08-15, as a RESERVATION. Updated by pass SF3,
2026-08-15: the registry now records what is EMITTED AND READ rather than what
is reserved, and the "IMPLEMENTED AS LANDED" subsection at the foot of this
section states exactly which of the reserved spellings survived contact with the
running system and which did not. SF2's reservation text is kept above it
unchanged, because a registry that quietly rewrote its own history would be
useless as a record.*

*SF2's original preamble, verbatim: "Every token below is RESERVED and NONE of
them is emitted, read or tested by this build. They are written down now because
SF2 is the pass that measured what the two additive vocabularies actually
contain, and what they contain is nothing."*

**THE MEASUREMENT.** `retCode { unsigned long long id; string value; }` is
declared in `Messenger.idl` and appears on `REDUCED_COSTS`, on
`SUBPROB_SOLUTION` and on two further topics. It has **NO PRODUCER AND NO
CONSUMER ANYWHERE IN THE FRAMEWORK**: no wrapper sets it, no listener reads it,
and `value`'s vocabulary is therefore EMPTY. That is not a gap this memo
discovered by accident -- `Messenger.idl` itself records that an earlier
`OVERALL_RESULTS` shape carrying a `retCode` was removed precisely because "those
fields had no producer anywhere in the framework". The field on the pricing
topics survived that removal and is still unused.

So the tokens below are not additions to a vocabulary; they are the vocabulary's
first entries, and their spelling is styled after the two lower-snake-case
vocabularies this system already has -- `pf_ColumnVerdictName`'s
(`admitted`, `rejected_nonimproving`, `rejected_cost`, `rejected_malformed`) and
`pf_DecompApp::pricingDiag`'s `outcome=` words (`sent`, `filled`, `timeout`,
`lost`, `write_failed`, `retry_ok`, `round_skipped`, `reported`).

**THE PROOF-STATUS TOKENS**, for `SUBPROB_SOLUTION.retCode.value` on a reply
that carries an EMPTINESS CLAIM. Only a k = 1 reply ever carries one (section
3), so a reply to a perturbed exchange never sets any of these.

| Token | RESERVED for | Means |
|---|---|---|
| `proven` | SF3 | the claim is the engine's own, and the engine reports `caps().proofStatuses` true. No debt, and no certification is owed |
| `unproven` | SF3 | the engine cannot certify its own negative claim. The claim stands, and what happens next is the policy's to decide |
| `uncertified_terminal_skip` | SF3 | unproven, and `policy.mode: terminal_only` skipped the inline certification. A DEBT is owed and is settled at the candidate-terminal interception |
| `uncertified_sampled_skip` | SF3 | unproven, and `policy.mode: sampled` drew above `sampleRate`. A DEBT is owed, and the draw that produced it is `pf_CertificationDraw(policy.seed, subproblemId, roundIndex)` |
| `certified_inline` | SF3 | unproven when made, and certified during the same round by an engine entitled to certify it. No debt |
| `certified_at_terminal` | SF3 | a previously uncertified claim discharged by the terminal interception. The debt is settled |
| `audit_failed` | SF3 | a certification FOUND AN IMPROVING COLUMN where the claim said there was none. It is a counterexample, not a disagreement about a value, and it escalates the run's remainder (section 5.4) |

**THE CERTIFY RIDER**, an additive command in the existing `PF_COMMANDS`
sequence that both pricing topics already carry:

| Reserved | Value | Free? |
|---|---|---|
| `pfCmd_ns::cmd_CERTIFY` | **27** | **yes, verified.** `pf_Globals.h` declares 22 command ids; the Solve group runs 20 (`SOLVE`), 21 (`WAIT`), 22 (`HALT`), 23 (`RESULTS`), 24 (`OVERLOOK`), 25 (`PAUSE`), 26 (`RESUME`), and 27 is unused by any id in the file |

27 rather than the next free number anywhere: the id groups are semantic in this
file (00-02 general, 10-11 process, 20-26 solve, 30-32 problem, 40-43 module,
50-52 service), and a certify rider is a SOLVE directive.

**NEITHER IS A WIRE CHANGE**, which is the whole point of writing them here
rather than in the IDL: no struct grows, no type support is regenerated, and a
peer that does not know a token reads a string it does not recognize or ignores
a command it does not implement -- exactly as it would for any other value.
Section 4's identical-vector fallback stands behind the rider for the peer that
cannot be relied on to do either.

#### 4.1.1 IMPLEMENTED AS LANDED (pass SF3)

*Added by pass SF3, 2026-08-15. Measured on lanes `pfe006-debt`,
`pfe006-sampled` and `pfe006-escalate`.*

**THE PROOF TOKEN IS TWO WORDS, NOT SEVEN, AND THAT IS A CORRECTION TO THIS
REGISTRY RATHER THAN A SHORTFALL.** SF2 reserved seven spellings for
`SUBPROB_SOLUTION.retCode.value`. Building the mechanism showed that five of
them are not statements the CHILD is in a position to make:

| Reserved token | As landed |
|---|---|
| `proven` | **EMITTED** on `retCode.value`, exactly as reserved |
| `unproven` | **EMITTED** on `retCode.value`, exactly as reserved |
| `uncertified_terminal_skip` | **NOT a wire token.** It is a MASTER-SIDE EVENT, `terminal_skip` |
| `uncertified_sampled_skip` | **NOT a wire token.** It is a MASTER-SIDE EVENT, `sampled_skip` |
| `certified_inline` | **NOT a wire token.** It is a MASTER-SIDE EVENT of that name |
| `certified_at_terminal` | **NOT a wire token.** It is a MASTER-SIDE EVENT of that name |
| `audit_failed` | **NOT a wire token.** It is a MASTER-SIDE EVENT, `audit_fail` |

**WHY.** A reply carries what the CHILD knows. The child knows whether its own
engine proved its own claim -- that is `proven` / `unproven`, and it is the one
fact the master cannot compute for itself. It does NOT know whether the claim
was skipped, sampled, deferred, settled at a terminal round or audited, because
every one of those is a decision the MASTER makes: the master adjudicates
against alpha, keeps the ledger, draws the sample, issues the rider and performs
the interception. A child that stamped `certified_at_terminal` on a reply would
be reporting a decision it did not make and could not see.

So the five remaining spellings survive with their exact meanings, as the
event vocabulary of section 6, emitted by the master to PF_LOG stderr. Nothing
in the registry was dropped; two of its entries turned out to be wire tokens and
five turned out to be events.

**THE EMITTED FORMS, verbatim as landed.**

The proof token, set by `pf_SubprobService_Solver_Manager::actionPackageSubprob-
SolutionForRmp()` **only when the binding's mode is not `always`**, so a default
run's reply carries the same empty `retCode` bytes it has always carried:

```
  SUBPROB_SOLUTION.retCode.value = "proven" | "unproven"
```

`proven` iff the engine reported a proved result (`caps().proofStatuses` true,
read through `pf_EngineSolveIsProven()`) and `PF_PRICING_FORCE_UNPROVEN` did not
force it down -- **or** the exchange carried the certify rider, in which case the
answer being published is an exact engine's and `proven` is true by
construction.

The certification events, emitted by `pf_DecompApp::solveRelaxedAll()`:

```
  block=<subprobServiceId>; round=<n>; event=proven_empty
  block=<subprobServiceId>; round=<n>; event=certified_inline[; draw=<17 digits>][; escalated=1]; proof_debt=<n>
  block=<subprobServiceId>; round=<n>; event=terminal_skip; proof_debt=<n>
  block=<subprobServiceId>; round=<n>; event=sampled_skip; draw=<17 digits>; proof_debt=<n>
  block=<subprobServiceId>; round=<n>; event=certified_at_terminal; proof_debt=<n>
  block=<subprobServiceId>; round=<n>; event=audit_fail; escalated=1; first_escalation=<0|1>; proof_debt=<n>
```

and the settlement, emitted ONCE at the true terminal round:

```
  event=terminal_settle; round=<n>; claims=<n>; certified_inline=<n>; skipped=<n>;
  certified_at_terminal=<n>; audit_failures=<n>; audit_settled=<n>; escalated=<0|1>;
  residual_debt=<n>; residual=<id>@<round>,...|none
```

`residual` NAMES the unsettled interior claims rather than only counting them:
an unsettled debt a reader cannot locate is a number rather than a record.

`audit_settled` (added by pass FR2) is the part of the certified totals that settled while the run was ALREADY escalated, split out so that `certified_inline - audit_settled` is a certified count with no audit failure standing behind it -- D7 identity 1 restated reads `claims == certified_clean + audit_settled + skipped`.

**THE RIDER LANDED EXACTLY AS RESERVED.** `pfCmd_ns::cmd_CERTIFY = 27`, declared
in `pf_Globals.h`'s Solve group, added to the `PF_COMMANDS` sequence the shared
request builder already sets. Verified free again at SF3 before it was taken:
the file declares 23 command ids and the Solve group runs 20-26.

**AND THE FALLBACK WAS NOT NEEDED.** Section 4's identical-vector fallback --
re-issue the same true vector and read the answer as a certification without any
new vocabulary -- is what the rider mechanism actually does anyway: the rider
IS the same true vector, and `cmd_CERTIFY` only removes the ambiguity about why
it was sent. A peer that ignored the command would still be answering the true
vector, and the master would still read its answer as a certification. The
fallback is therefore not a second path to maintain; it is the first path with
one command removed.

---

## 5. PROOF DEBT -- certify what matters, and settle what you skipped

### 5.1 The policy modes

`solver.guarantee.certification.policy.mode` is the whole vocabulary:

| Mode | Child-side behavior on an UNPROVEN k=1 EMPTY claim | State at SF0 |
|---|---|---|
| `always` | certify inline, exactly as E4's referral does today | **ACCEPTED from SF0** -- identical semantics to an absent block |
| `terminal_only` | skip every inline certification; stamp a debt event; mark the reply uncertified | ratchet entry **S2**, retires at **SF3**, lane `pfe006-debt` |
| `sampled` | certify with probability p = `sampleRate`, from `Bernoulli(p)` over a SplitMix64 stream seeded by `(policy.seed, subproblemId, roundIndex)`; otherwise stamp a debt event and mark the reply uncertified | ratchet entry **S3**, retires at **SF3**, lanes `pfe006-sampled` and `pfe006-escalate` |

**The evaluation is CHILD-SIDE and it applies to exactly one situation**: a
k = 1 reply that is EMPTY (the negative claim) from an engine that cannot prove
it (`caps().proofStatuses` false, or the E4 test hook). A reply carrying a
column is a proposal the master verifies for itself and needs no certificate. A
claim from an engine entitled to make it is already proven and generates no
debt. The policy only ever decides what to do about a claim that is BOTH
terminal-capable and unproven.

**`always` is not a new behavior and does not pretend to be.** It is today's
E4 path spelled out. That is precisely why it can be ACCEPTED at SF0 while the
other two modes are refused: accepting it changes nothing, and refusing it would
refuse a document that describes what the runtime already does.

### 5.2 The ledger

Every skipped certification stamps a debt event and marks the reply uncertified,
and the MASTER keeps the ledger. The child records what it did; the master
records what it is owed, per block per round, and carries the running total
through the run. A debt the child alone knew about would be a debt nobody could
settle.

### 5.3 CANDIDATE-TERMINAL INTERCEPTION

This is the mechanism that makes the whole policy safe, and it is worth stating
before any of its details:

> **THE TERMINAL INVARIANT. No run converges on an unproven, uncertified
> claim.**

The rule is STRUCTURAL. It is not a mode, not a default, not a setting, and
there is no combination of policy values that switches it off:

```
  when every participating block has claimed EMPTY for this round
  and at least one of those claims is UNCERTIFIED:

      the master does NOT return empty to DIP.
      It RE-ISSUES the SAME TRUE VECTOR to exactly the uncertified blocks,
      with the certify rider set,
      and returns empty to DIP only after every claim in the round
      is proven-or-certified.
```

The interception point is the only place in a column-generation run where an
uncertified emptiness claim can do damage: the moment the master would act on
"no block has anything" by ending the loop. Everywhere else an unproven claim
costs at most an extra round. Here it costs the answer. So the debt is settled
exactly there, and `terminal_only` -- the mode that skips every inline
certification -- is not a mode that skips certification. It is a mode that
DEFERS all of it to the one round where it is load-bearing, which on a run with
many rounds and one terminal round is most of the certification cost removed and
none of the guarantee.

**The settlement stamp**, emitted once at the interception:

```
  { claims, certified_inline, skipped, certified_at_terminal,
    audit_failures, escalated }
```

`claims` is the number of emptiness claims the run saw; the next three account
for all of them; and the last two are section 5.4. A settlement whose
`skipped != certified_at_terminal + (claims still proven by their own engine)`
is an accounting failure, and stating the identity here is what makes it
checkable.

### 5.3.1 THE MECHANISM AS BUILT (pass SF3)

*Added by pass SF3, 2026-08-15. Everything above this subsection is the design
as SF0 stated it; this is what executes, and where the two differ the difference
is stated rather than smoothed over.*

**THE ADJUDICATION IS MASTER-SIDE AND IT IS BYTE-EQUAL TO DIP'S OWN TEST.**
Section 5.1 said the evaluation is CHILD-SIDE. **It is not, and the reason is
finding D5a's other half.** The child compares its pricing objective against
ZERO, because the child never receives the block's convexity dual (section 9,
and `pf_SubprobService_Solver_Manager.cpp`'s own comment says so). DIP admits a
column against ALPHA. So a child-side "is this claim empty" test and DIP's own
"is this column improving" test are different tests, and a ledger built on the
first would record claims DIP does not believe in and miss claims it does.

Pass SF3 closed that gap by capturing alpha (section 9.6's route, taken), and
the claim test is now the composition of DIP's own two steps:

```
  DecompAlgo.cpp:6420   (*it)->setReducedCost((*it)->getReducedCost() - alpha);
  DecompAlgo.cpp:5259   if (varRedCost < - m_param.RedCostEpsilon) { ...push... }

  =>  a reply's raw reduced cost rc is IMPROVING iff  rc < alpha_b - RedCostEpsilon
```

and `pf_ColumnVerifier.h` tests `(sum - threshold) < -tolerance`, called with
`threshold = alpha_b` and `tolerance = m_param.RedCostEpsilon`. Same epsilon
source, same strictness, and the same expression in the same order of
operations -- DIP subtracts alpha and then compares with minus epsilon, and so
does the verifier, because `rc < alpha_b - RedCostEpsilon` and
`(rc - alpha_b) < -RedCostEpsilon` can part in the last bit of a double at the
threshold. The point the verifier reads is the point the column builder
builds: the block's own columns alone (a column the master holds for itself is
not priced), with the origin read as a point like any other.

> **A block's k = 1 reply is an EMPTINESS CLAIM iff it carries no point, or its
> recomputed true reduced cost fails that inequality.** Joined with the reply's
> proof token: a PROVEN empty settles natively and is logged, not ledgered; an
> UNPROVEN empty is a ledger claim.

**WHAT THE ALPHA TEST BUYS, MEASURED.** On `pfe006` it is the difference between
the right ledger and a ledger with two phantom claims in it. At round 1 -- DIP's
phase-I round -- child A's folded cost is 0 against `alpha_A = 0.5`, and
`0 < 0.5 - 0.0001` ADMITS, so the reply is an improving column and not a claim at
all. A test against zero would have called it empty. The lanes assert the
absence of any claim at rounds 1 and 2 for exactly this reason: **alpha kills the
phase-I phantom**, and that is asserted rather than assumed.

**THE CLAIM SCHEDULE, DERIVED THEN MEASURED.** Reading the folded costs and duals
straight off the fixture's own K = 1 trace (`tests/fixtures/pfe006/README.md`
s4.1) under the inequality above:

| round | A: rc vs alpha | A | B: rc vs alpha | B |
|---|---|---|---|---|
| 1 | 0 vs 0.5 | admits -- no claim | 0 vs 0.75 | admits -- no claim |
| 2 | -1 vs 1 | admits -- no claim | -17.5 vs 7 | admits -- no claim |
| 3 | 1 vs 1 | **CLAIM** | 0.4 vs 7 | admits -- no claim |
| 4 | 1 vs 1 | **CLAIM** | -4 vs -1.25 | admits -- no claim |
| 5 | 1 vs 1 | **CLAIM** | -1 vs -1/3 | admits -- no claim |
| 6 | 1 vs 1 | **CLAIM** | 0 vs 0 | **CLAIM** |

Five claims: A at 3, 4, 5, 6 and B at 6 -- which is the fixture's exhaustion
table (s4.2) exactly, and which both `pfe006-debt` and `pfe006-sampled` measure
exactly.

**RIDER MECHANICS.** A rider is an ORDINARY REDUCED-COSTS EXCHANGE and nothing
more:

* it carries **the same true vector** the k = 1 exchange carried -- `redCostX`,
  unperturbed -- built by `buildReducedCostsForBlock()`, which is CALLED and not
  modified, so the request shape is byte-identical to every other exchange's;
* `cmd_CERTIFY` is appended to the commands that builder already set, so the
  rider is additive payload on an existing field;
* **`iterCount` advances**, because `buildReducedCostsForBlock()` advances the
  RMP-to-subprob counter on every call. Each rider is therefore a FRESH LEGAL
  exchange that the child's monotonic stale-price guard has no reason to drop --
  the same discipline SF2's farmed exchanges follow;
* the reply table is **re-armed** per block before the publish, and the collect
  is the same arm-publish-then-collect the k = 1 exchange uses;
* **no new state and no new event.** The round still raises
  `ev_generated_reduced_costs` once and exactly one terminal event, both decided
  by `filledCount` and `publishedBlocks`, which count the k = 1 exchange and
  nothing else. All three lanes assert zero `state.command_rejected` records on
  every stream, and the 76-row CSV gains nothing.

**THE CHILD'S PART IS A SUPPRESSION AND A TOKEN.** Under any mode but `always`
the child stops taking the E4 inline certification initiative -- and the REFUSE
arm is suppressed with it, deliberately: `action=refuse` means "an uncertified
round may not close the loop", and under a deferring policy the round is not
closing the loop, it is being deferred, with the terminal invariant guaranteeing
it will be certified before any run converges on it. A `cmd_CERTIFY` rider then
forces the certification machinery unconditionally and the certified answer
becomes the reply. Unconditionally includes a candidate whose solve FAILED on
the rider's request: a failed candidate is no answer, the certifier is still
called, on a clean container, and its answer is the reply (the leaf says
`PF_LEAF_PRICE event=candidate_failed_on_rider ... next=certifier`; the lane
`pf_e2e_fi_rider_candidate` drives it with the chaos flag
`fail_rider_candidate`). Only a certifier that fails too answers a rider with
a failure.

**THE INTERCEPTION, as built.** After the k = 1 collect, the adjudication and
any inline riders: if EVERY block's k = 1 was adjudicated empty AND any claim is
unproven-uncertified, riders go to exactly those blocks. A rider reply
confirming empty is `certified_at_terminal` and the debt leaves the open ledger.

**A CANDIDATE TERMINAL IS DECIDED BY THE ADJUDICATION, NOT BY AN EMPTY
`varsPerBlock`, and that distinction was MEASURED rather than anticipated.** At
`pfe006`'s round 6 both children DO return a point -- A returns `a3`, B returns
`b4`/`b5` -- and the existing builder builds both, so `blocksAnswered` is not
empty. Every one of those points fails `rc < alpha_b - RedCostEpsilon`, which is
precisely the test DIP is about to apply before declaring convergence. A first
cut of this pass gated the settlement on `blocksAnswered.empty()` and emitted no
settlement at all on a run whose ledger was otherwise exactly right; the fix was
to read emptiness off the adjudication, which is the only definition of the word
that agrees with DIP's.

**ESCALATION.** An audit failure sets a RUN-scoped flag that does not
de-escalate: every subsequent unproven empty claim gets an immediate rider and
NO DRAW IS TAKEN for the run's remainder. Lane `pfe006-escalate` measures that
directly -- after `audit_fail` at round 2, the recorded event stream carries
`certified_inline` at rounds 3, 4 and 5 with **no `draw=` field on any of them**,
because the policy stopped being consulted.

### 5.4 AUDIT FAILURE and escalation

**An AUDIT FAILURE is a certification that FINDS AN IMPROVING COLUMN where the
candidate engine claimed there was none.** It is not a certification that
disagrees about an objective value or a tolerance: it is a counterexample to the
negative claim, produced by an engine entitled to produce it.

It is the most informative event this system can emit, because it is direct
evidence that the candidate engine's emptiness claims are not to be trusted on
THIS problem, at THIS tolerance, on THIS machine -- a fact no static capability
declaration could have supplied.

The response is an ESCALATION, and it is a property of the RUN rather than of
the round:

> On the first audit failure, the run's REMAINDER moves to
> rider-on-every-exchange: every subsequent emptiness claim from any block is
> certified, whatever the policy says. The escalation is stamped, and it does
> not de-escalate.

The policy is a budget, and an audit failure is the evidence that the budget was
set wrong. A system that noted the counterexample and carried on sampling would
be using a measurement to produce a statistic instead of a decision.

### 5.5 WHAT THE POLICY ACTUALLY SAVES -- MEASURED, on `pfe006`

*Added by pass SF3, 2026-08-15. Every number is a settlement stamp read off a
green lane in this campaign, not an estimate.*

`pfe006` presents **five unproven emptiness claims** (child A at rounds 4, 5, 6
and 7; child B at round 7 -- *corrected by pass PFE-R, 2026-09-20: these read
3, 4, 5, 6 and 6 until `050c785` (BH3-D, `InitVarsLimit=0`) started every
campaign in DIP's Phase I and added one pricing round*), and mode `always` -- E4's behavior, and this
runtime's behavior with no policy at all -- certifies every one of them inline.
That is the baseline the other two modes are measured against.

| Mode | Certifications SPENT | Where | Debt left | Guarantee |
|---|---|---|---|---|
| `always` | **5** | all five inline | 0 | full |
| `terminal_only` | **2** | 0 inline + 2 at the interception | 3 interior, NAMED | **identical** |
| `sampled` p=0.5 | **3** | 2 inline + 1 at the interception | 2 interior, NAMED | **identical** |

*Corrected in place by pass PFE-R, 2026-09-20. Cause: `050c785` (BH3-D,
`InitVarsLimit=0`) starts every campaign in DIP's Phase I with no columns, so
`R1` is 7, not 6, and the claims fall one round later. The `always` and
`terminal_only` rows are unchanged by that (a pure +1 translation, DEBT-O). The
`sampled` row is NOT a translation: the draw is keyed on `(seed, child, round)`,
so different tuples are drawn. SF3 measured `4 = 3 inline + 1`, `1 interior`;
under the seven-round schedule the draws are A r4 SKIP, A r5 CERTIFY, A r6 SKIP,
A r7 SKIP (overridden at the terminal), B r7 CERTIFY, which is `3 = 2 inline +
1` with 2 interior claims named (`10058@4,10058@6`). Derived by hand from
`pf_SpeculationPrng.h` and then confirmed by lane `pfe006-sampled`
(`pfer_oracles_*.md` section 4). `z* = -61` and the guarantee are unchanged.*

**`terminal_only` buys the whole guarantee for two certifications instead of
five, on a fixture with seven rounds (six until `050c785`) and one terminal round.** That ratio is not a
property of this fixture: the terminal invariant is load-bearing at exactly ONE
round of any run, and every certification spent at an interior round buys
information that the run's own next round would have produced anyway. The saving
therefore grows with the round count, which is the case a real column-generation
run is always in.

**AND THE GUARANTEE IS UNCHANGED IN ALL THREE ROWS.** Every mode returns `-61`,
which is the same optimum lane `pfe006-k1` reaches with no policy at all. That
is the claim the table exists to make: the policy decides WHEN a claim is
checked and never WHAT the answer is.

**WHAT THE RESIDUAL DEBT IS, AND WHY IT IS NOT A GAP.** The three interior claims
`terminal_only` leaves unsettled (A at rounds 3, 4 and 5) are claims the run
never acted on: A said "nothing" at round 3 and the run continued, because B
still had columns. An interior claim that is wrong costs at most an extra round;
only a TERMINAL claim that is wrong costs the answer. The debt is reported, and
NAMED, precisely so that a reader can see which claims were taken on trust --
rather than being told a number that sounds like a defect and is not one.

---

## 6. STAMP VOCABULARY

**All of it goes to the PF_LOG structured stderr stream. Not one byte of it
goes to stdout**, which is a harness-parsed path and is not this campaign's to
extend.

**The farm stamp -- one per block per round:**

```
  { engine, K, K_effective, proposed, distinct, admitted,
    rejected_nonimproving, rejected_cost }
```

| Field | Meaning |
|---|---|
| `engine` | the engine the module's document binds for the block (its `engine` attribute), or `unknown` where it names none -- not reported by the solver (section 3.2) |
| `K` | the farm size the document asked for (`solver.speculation.columns`) |
| `K_effective` | the exchanges actually issued for this block this round |
| `proposed` | candidates received, k = 1 included |
| `distinct` | survivors of the (support, values) hash |
| `admitted` | `DecompVar`s actually built |
| `rejected_nonimproving` | benign, section 2 |
| `rejected_cost` | **must be 0**, section 2 |

`proposed >= distinct >= admitted + rejected_nonimproving + rejected_cost`
holds by construction, and a stamp that violates it is a defect in the counter,
which is why all six counts are emitted rather than the two that a reader
usually wants.

**The certification events -- one per decision:**

```
  certified | sampled_skip | terminal_skip | rider_certify
            | audit_fail   | terminal_settle
```

Each carries `proof_debt`, the running count of unsettled claims at the moment
the event was emitted, so the debt is legible at every point in the log rather
than only in the settlement. `terminal_settle` carries the settlement stamp of
section 5.3.

**Why six event names rather than a `certified: true|false` flag.** `certified`,
`sampled_skip` and `terminal_skip` are three different reasons for the same
outcome, and the difference between them is the difference between a policy
working as configured and a policy nobody meant to set. A boolean would make
them indistinguishable in the one artifact anyone reads after a bad run.

---

## 7. OUT OF SCOPE, AND THE ROADMAP

Each row is out of v1's scope for a stated reason, not for lack of interest.
The first is the one with published prior art and it is cited.

1. **Asynchronous mid-round admission.** The v1 farm is SEQUENTIAL: exchange
   k + 1 is issued after exchange k completes. A column that arrives while the
   master is still gathering could be admitted the moment it lands, which is the
   asynchronous column-generation shape studied by **Basso, S. and Ceselli, A.,
   "Asynchronous column generation", Computers & Operations Research, 2022**.
   It is out of v1 because it changes the master's wait discipline, which is the
   part `dip_batch_pricing_memo.md` records as load-bearing for the existing
   batch-pricing override.
2. **GPU-batched K in one API call.** cuOpt can solve a batch of instances in
   one call; K perturbed instances is exactly such a batch. It would collapse
   the K solves of one round into one device call -- and it is a child-side
   shape, so it needs item 3 first.
3. **Child-side multi-column replies.** The IDL-era item. `SUBPROB_SOLUTION`
   carries one column (section 4), so K columns from one child in one reply
   requires a wire change. Named as the plan's natural successor rather than as
   a shortcoming of it.
4. **Certify-what-you-execute horizon semantics.** A stronger contract than the
   terminal invariant: certify every claim whose consequences reach a stated
   horizon, rather than every claim at the terminal round. It needs a definition
   of "reach" that this build cannot yet compute.
5. **Feasibility leases.** A child that has proved its block infeasible under an
   allocation could lease that fact for a bounded number of rounds instead of
   re-proving it. It is a resource-directed idea and belongs beside Benders cut
   pooling.
6. **Disturbance cones.** A principled replacement for the scalar `epsilon`: a
   perturbation confined to a cone in which the block's basis is known to be
   stable, so a perturbed solve is guaranteed to be a different vertex of the
   same polyhedron rather than a random neighbor.
7. **Elastic decomposition.** Varying the block partition itself as the run
   proceeds. It is the largest item on the list and it changes the graph, not
   the pricing.
8. **Per-column feasibility re-audit.** v1 re-verifies REDUCED COST master-side
   and trusts the child's block feasibility, because the child solved the
   block's own constraints and the master does not hold them. A master-side
   feasibility re-audit needs the block model master-side, which is a different
   decomposition.
9. **Results-plane schema changes.** No `pf.results_envelope.v1` field carries a
   farm stamp or a debt ledger today, and this campaign adds none. The stamps
   are PF_LOG events; making any of them a results-document field is a contract
   change that would earn its own pass.

---

## 8. TEST HOOKS

Two, and the second lands with SF3. **Both are ONE-DIRECTIONAL, and the
direction is the whole point.**

| Hook | Pass | Forces |
|---|---|---|
| `PF_PRICING_FORCE_UNPROVEN` | **exists, E4** | the named child's reply is marked UNPROVEN, so the certification path is reachable from an engine that would otherwise prove its own claims |
| `PF_PRICING_FORCE_FALSE_EMPTY` | **LANDED, SF3** | the named child's k = 1 claim is EMPTY **and** UNPROVEN, with the column it actually found SUPPRESSED. It manufactures the audit failure of section 5.4 -- a claim that is false, from an engine not entitled to make it -- which is the only way to exercise escalation without waiting for an engine to be wrong |

> **THE ONE-DIRECTIONAL RULE. Nothing can force PROVEN, and nothing can force a
> certification SKIPPED that policy or rider would have performed.**

A hook that could force `proven` would be a hook that manufactures a
certificate, and the whole point of `proofStatus` is that it is something a node
SAID rather than something the harness arranged. A hook that could suppress a
certification the terminal interception requires would be a hook that switches
off the terminal invariant, which section 5.3 says is impossible to configure
away -- and a test hook is a configuration.

Both hooks therefore make the system do MORE work and make more claims
suspect. Neither can make it do less, and neither can make a claim look better
than it is.

---

## 9. FINDING D5a -- THE CONVEXITY DUAL IS NOT REACHABLE AT THE BATCH HOOK

*Added by pass SF2, 2026-08-15. Measured, not argued. No vendor file was edited
and none will be by this campaign; the finding is recorded so that SF3 can pin
it.*

### 9.1 What the honest threshold would be

DIP admits a `DecompVar_Point` of block `b` iff its reduced cost MINUS that
block's convexity dual beats the tolerance. `DecompAlgo.cpp:6420` subtracts
`alpha` from every returned point of the block, and `DecompAlgo.cpp:5259` then
tests `varRedCost < -m_param.RedCostEpsilon`. A master-side gate that matched DIP
exactly would therefore test a candidate against

```
        alpha_b  =  u[nBaseCoreRows + b]
```

where `u` is the round's master dual vector.

### 9.2 The hook's declaration, VERBATIM

`$COIN_OR_INSTALL_DIR/include/coin/DecompApp.h` (and identically
`vendor_patches/dip/0001-batch-pricing-hook.patch`):

```
   virtual DecompSolverStatus solveRelaxedAll(const double*  redCostX,
					      const double*  origCost,
					      const std::vector<int>& blocks,
					      std::map<int, DecompVarList>&
					                     varsPerBlock,
					      std::set<int>& blocksAnswered) {
      return DecompSolStatNoSolution;
   }
```

and the paragraph of its own comment that answers the question, verbatim:

```
    * Reduced costs are returned exactly as solveRelaxed() returns them, that
    * is WITHOUT the convexity dual subtracted: DecompAlgo applies that
    * adjustment to every returned DecompVar_Point itself, so the two entry
    * points stay interchangeable. That is also why no alpha is passed in.
```

Compare the per-block hook, which DOES receive it:

```
   virtual DecompSolverStatus solveRelaxed(const int          whichBlock,
					   const double*      redCostX,
					   const double       target,
					   DecompVarList&     varList)
```

`target` is `alpha`. The batch hook has no such parameter, deliberately.

### 9.3 Nor is it reachable, and THAT HALF WAS MEASURED

`DecompAlgo::getMasterDualSolution()` is public, and
`m_modelCore.getModel()->nBaseRows` is public on the application itself
(`DecompAlgo.cpp:512` assigns the algorithm's core model FROM the application's,
so it is the same object). Alpha therefore looks two accessors away -- through a
`DecompAlgo*`.

**This application never holds one.** The DIP driver that actually runs is the
FREE function `DecompAuto(DecompApp* milp_ptr, ...)` at
`pf_RmpService_Solver_Manager.cpp:1166`, which constructs its `DecompAlgoPC` into
a FUNCTION-LOCAL and hands it to `AlpsDecompModel` without telling the
application. The member `pf_DecompApp::DecompAuto` -- the only place
`pf_DecompApp::m_Algo_ptr` is ever assigned -- **HAS NO CALLER ANYWHERE IN THE
TREE**, so `m_Algo_ptr` is NULL for the whole life of every `pf_DecompApp` in the
RMP service.

That was not deduced and then trusted. A first cut of pass SF2 did reach through
`m_Algo_ptr`, with a documented fallback to 0 when the pointer was null, and
emitted the threshold it used into every farm stamp. **Every stamp of the first
`pfe006-farm` run read `threshold=0`** -- the fallback, never the recovery. The
recovery was then removed rather than left in place, because a pass must not
ship a path it never exercised.

### 9.4 The threshold this build uses, and what it costs

**0, the conservative filter.** A candidate is admitted iff its recomputed
reduced cost is strictly below `-RedCostEpsilon`.

* against a POSITIVE alpha it is strictly TIGHTER than DIP's own test, so a
  block whose k = 1 folded cost is positive but still below its convexity dual
  does not enter the round's farm at all -- the filter LOSES farms;
* against a NEGATIVE alpha it is looser, and that costs nothing, because DIP's
  own untouched acceptance math is the final arbiter of what enters the RMP: a
  column this gate admits and DIP rejects is simply not built into the master.

**It can lose a farm. It can never admit a column DIP would not.** On `pfe006`
it declines the round-1 and round-3 farms, both of which the campaign plan's own
analysis calls provably inert, and it keeps the round-2 farm that produces `b3`
-- so the objective (-61) and the round count (5 against 6) are exactly what the
hand mathematics predicted. Section 9.5 has the full comparison.

### 9.5 The measured farm schedule, both thresholds side by side

`pfe006-farm`, K = 4, epsilon 0.2, seed 20260815, both children on `highs`. The
folded costs are pass SF1's, read off the K = 4 trace in the fixture's
`README.md` section 5.

| round | `t` | block | k = 1 folded cost | alpha | gate at 0 | gate at alpha |
|---|---|---|---|---|---|---|
| 1 | phase I | A | 0 | 0.5 | no farm | would farm (inert) |
| 1 | phase I | B | 0 | 0.75 | no farm | would farm (inert) |
| 2 | 212 | A | -1 | 1 | **FARMS** | farms |
| 2 | 212 | B | -17.5 | 7 | **FARMS** | farms |
| 3 | 260 | A | 1 | 1 | no farm | no farm |
| 3 | 260 | B | 1.5 | 7 | no farm | would farm (inert) |
| 4 | 736/3 | A | 1 | 1 | no farm | no farm |
| 4 | 736/3 | B | -1 | -1/3 | **FARMS** | farms |
| 5 | 248 | A | 1 | 1 | no farm | no farm |
| 5 | 248 | B | 0 | 0 | no farm | no farm |

Three stamps rather than five, and the two that decide the run are both present.
**Neither threshold reproduces the campaign plan's pinned stamp table exactly**:
the plan enumerates a round-3 farm, which only the alpha gate produces, and does
not enumerate the round-1 farms, which only the alpha gate produces either. The
gate at 0 matches the plan's table on four of its five rounds; the gate at alpha
would match at round 3 and add two rounds the table does not mention.

### 9.6 The route SF3 should take

`DecompApp::getDualForGenerateVars(const double* dual)` is a virtual the vendor
calls with the round's dual vector at `DecompAlgo.cpp:4692`, immediately BEFORE
the batch pre-hook, and its default returns NULL. Overriding it on
`pf_DecompApp` captures `u` exactly, with **no vendor edit** and no change to the
hook -- the application would simply record the pointer and return NULL so the
vendor's own `u` continues to be used. It needs one member on
`pf_DecompApp.h`, which pass SF2 does not own.

Alternatively `pf_RmpService_Solver_Manager.cpp`'s free `DecompAuto` could hand
the application the algorithm it builds, which is a one-line
`setDecompAlgo(theAlgo)` in a file pass SF2 also does not own.

Either is a small, contained change. Neither is a vendor edit, and that is why
this finding is a REPORT rather than a patch.

### 9.7 AS BUILT AT FR4 -- the guard widened, and the gate moved to `alpha_b`

**Pass SF3 took the first route in 9.6** and overrode
`getDualForGenerateVars()`, capturing `u` with no vendor edit. But it put the
capture behind a guard that fired **only when the run carried at least one
certification policy**, because that was the only consumer SF3 shipped and a
defaults-off contract was what kept the inherited matrix byte-stable across a
relink.

**That guard is why the first FR4 attempt stopped AMBER.** `pfe006-farm` carries
a speculation block and **no** certification policy, so the capture never fired
on the farm lane and the gate read `threshold=0` on every stamp even with the
alpha gate compiled in. The arithmetic was fine -- measured on `pfe006-escalate`,
which carries both, the gate reproduced SF2's alpha column to six figures --
there was simply no alpha at the farm gate to read.

**FR4 (pass B2) widened the guard** rather than opening a private channel to the
farm:

```
BEFORE:  if (policies.empty()) return NULL;
AFTER:   if (policies.empty() && farmSpecs.empty()) return NULL;
```

One attribute fetch, read by both codecs. Alpha is now captured **once** and
consumed coherently by all three of its consumers -- the farm's admission gate,
the adjudication, and the rider reader -- instead of by one of them through a
side channel. A document carrying neither block still captures nothing and still
returns NULL, which is what keeps every other lane byte-identical.

**WHY WIDENING A SHARED GUARD IS SAFE, as a control-flow argument rather than an
appeal to a green matrix.** Widening flips `m_HaveCapturedDuals` from false to
true on exactly one class of document: speculation-carrying, certification-free.
On such a document the adjudication and the rider reader are not merely inert,
they are **unreached** -- both sit inside `if (!certK1.empty())`, and `certK1` is
populated only for a block whose service carries a certification policy. So the
farm's admission gate is the only consumer the widening can reach, and every
other consumer on every other lane sees byte-identical inputs. Measured on
`pfe006-farm`: six farm stamps, and zero claims, zero adjudications, zero riders.

**THE MEASURED SCHEDULE, on both children.** `pfe006-farm` now reproduces the
`gate at alpha` column of section 9.5 exactly -- six stamps, `1A`, `1B`, `2A`,
`2B`, `3B`, `4B` -- with the thresholds the gate actually used:

| stamp | block | measured `threshold` | 9.5 `alpha` |
|---|---|---|---|
| round 1, `10058` | A | `0.5` | 0.5 |
| round 1, `10048` | B | `0.75` | 0.75 |
| round 2, `10058` | A | `1` | 1 |
| round 2, `10048` | B | `7` | 7 |
| round 3, `10048` | B | `7` | 7 |
| round 4, `10048` | B | `-0.333333` | -1/3 |

*Corrected in place by pass PFE-R, 2026-09-20; the table above and the sentence
below are FR4's measurement of the PRE-`050c785` start and are kept as that
record. Since `050c785` (BH3-D, `InitVarsLimit=0`, Phase-I start) `R1 = 7` and
the farm schedule is SEVEN stamps -- `1A`, `1B`, `2A`, `2B`, `3A`, `3B`, `4B` --
with thresholds `1`/`1` (round 1, Phase I on the zero vector), `0.5`/`0.75`
(round 2, Phase I on the usage vector), `1`/`7` (round 3, `t = 212`, the farm
that PAYS, now `distinct 3`: the round-3 multipliers make `b4` and `b3` optimal)
and `7` (round 4 B, `t = 800/3`, inert); 21 farmed exchanges. Every one of those
numbers was derived by hand and then reproduced by the lane. The ROUND COUNT is
the open item: the hand trace has FIVE productive rounds against `R1 = 7`, and
the lane measures SIX, the sixth being DIP re-pricing at unchanged duals after
one cut-phase visit. See `pfer_oracles_*.md` section 5 and its owner question;
`assert_pfe006_farm.sh` was therefore NOT edited by PFE-R. `z* = -61` is
unchanged. close1 (B34): the round count is no longer open -- since PFE-R2 the
lane pins five PRODUCTIVE rounds and tolerates at most one repeat round at
unchanged duals (`tests/fixtures/pfe006/README.md` s11).*

The theorem oracles are unmoved, which is the point: objective **-61**, **5**
pricing rounds against R1 = 6, round-2 stamps on **both** children, and **no**
farm stamp at round 5. The three farms the conservative filter used to decline
are the three the campaign plan calls provably inert, and all three admit
exactly their own `k = 1` point (`distinct 1`).

`pfe006-escalate` moves too, and by design: it already captured, so what changed
is that its farm gate now reads the alpha it was already holding -- 2 stamps
become 4 (rounds 1-4 on child B, thresholds `0.75/7/7/-0.333333`). Its
adjudication, riders and settlement are unchanged.

**LEDGER ENTRY 5 IS TAKEN, AND AMENDED.**
[`sf_campaign_close.md`](sf_campaign_close.md) section 5 entry 5 reads *"the
change is one identifier"*. As built it is **one identifier AND one guard**: the
identifier at the farm's per-block threshold, and the widening of the shared
capture guard that makes an alpha exist there to name. The entry's stated reason
for not taking it -- *"`pfe006-farm`'s byte-stability is load-bearing evidence"*
-- was retired deliberately under FR campaign plan Rev 1.9 and replaced with a
stronger pin: the lane is re-pinned to section 9.5's `gate at alpha` column and
asserts all six stamps, and `assert_pfe006_escalate.sh` gained farm-stamp
assertions so a lane that moves is a lane that says so.

**FOLLOW-UP -- GENERAL DYNAMIC INERT-FARM DETECTION.** Three of `pfe006-farm`'s
six farms are inert, and the run pays three perturbed exchanges for each of
them. Inertness is currently established by HAND, per fixture, from the folded
costs: round 1 because a multiplicative perturbation fixes zero, round 3 because
the gap from `b5` to `b4` exceeds what a 20% perturbation can cross. Neither
argument is available to the master at run time. A general mechanism -- bounding
the reachable perturbation of the argmin from the k = 1 point and the epsilon,
and declining to farm when the bound cannot cross the runner-up gap -- would let
the gate keep the farms that can pay and skip the ones that provably cannot.
That is a research question, not a defect, and nothing in this campaign depends
on it.

---

## TI-F ADDENDUM -- THE TERMINAL INVARIANT, ENFORCED

s5.3 states the invariant -- **NO RUN CONVERGES ON AN UNPROVEN, UNCERTIFIED
CLAIM** -- and says it is structural, not a mode. Until pass TI-F that was true of
the SETTLEMENT STAMP and not of the RUN. Five things are now on the record.

**1. THE ARM.** A candidate-terminal round holding any claim whose certify-rider
reply was never READ ends the run: `solver.terminal_claim_unsettled` in
`serviceErrors[]`, envelope `error`, application exit 9, with the claim, the round
and the cause named. It is one `if` at the settlement site, it is not configurable,
and it is guarded only on `!abortRequested()` so that a document's own `fail_run`,
when it has already fired, keeps its own name and its single envelope entry.

**2. "SETTLED" IS A RIDER REPLY THAT WAS READ.** Not "a rider was published", not
"the policy chose to certify", and not "the claim is no longer skipped".
`claim.certified = true; m_CertifiedInline++` is assigned where the policy DECIDES,
before the rider exists; a predicate that read `!skipped` therefore counted an
inline claim whose rider never answered as settled, and the stamp fired counting it
(TI-FD F4b: `rider_reply ... outcome=timeout` and `event=terminal_settle;
certified_inline=5` at the same millisecond). An inline claim left unsettled is now
DEMOTED to named residual debt (`event=inline_unsettled`) and the run continues at
a non-terminal round; at a candidate terminal the arm ends it.

**3. MIXED-POLICY DOCUMENTS.** A block that carries no certification policy is
judged by the SAME alpha inequality as one that does. It used to be judged by
MEMBERSHIP in `blocksAnswered`, and membership is not emptiness: an exact engine
answers the terminal round with its best NON-IMPROVING point, the frozen path
builds it, and the round was declared non-terminal -- so on a document where some
block certifies and some does not, the interception never ran at all and the
policy-carrying child's terminal claim was never asked about (TI-FD F4a, lane
`pfe006-mixed-policy`). `placement.local` blocks were not read at all, which was
the mirror-image false POSITIVE; they are read now. Blocks absent from
`blocksAnswered` still contribute nothing and are treated as empty, which is the
conservative direction: it can only issue a rider that was not strictly needed.

**4. ONLY A NON-IMPROVING POINT IS A DANGEROUS LIE.** An empty VECTOR cannot move
the answer. `buildVarForBlock()` declines it, the block stays out of
`blocksAnswered`, and DIP re-prices it with its own CBC -- the batch-pricing hook's
own contract. The lie that costs the answer is a POINT the master already holds:
the block IS in `blocksAnswered`, DIP receives the batch status `Optimal`, and
believes it. That is why `PF_PRICING_FORCE_FALSE_EMPTY` gained the `:stale` arm,
and why lane `pfe006-stale-caught` -- the same lie with the certifier free to
answer -- is the first lane in which a lie that COULD have moved the answer is
caught and the optimum recovered.

**5. TWO LIMITATIONS, RECORDED RATHER THAN CLOSED.**

*The once-only stamp.* `m_SettlementEmitted` latches, and DIP has been observed
pricing a further round after the stamp, with two further claims and identical
child objectives -- a re-price at unchanged duals whose cause inside DIP is not
established by these logs. A MILP master that branched would do this at every node.
The arm is deliberately NOT gated on the latch, so soundness does not depend on the
answer; the stamp's own once-only semantics are left exactly as they were, and
changing them is a separate pass.

*The empty-vector semantics.* Since B1 a candidate engine whose true pricing
optimum is `x = 0` publishes `solver.invalid_result` and is Substituted, so the
"reply carries no point" half of the emptiness definition is reachable only when
the reply wins a cross-topic race against that record. That is not a soundness
problem -- see 4 -- but the two statements disagree, and TI-F did not touch either.

## CERT1 ADDENDUM (19.B12) -- THE MASTER SETTLES A CLOSING CLAIM ONLY ON A PROOF

TI-F made the terminal invariant structural for blocks that carry a
certification POLICY. cert1 extends it to every block, by one rule: **a closing
claim is settled only on `proven`.**

- **The token is always there.** Every leaf reply carries `proven` or
  `unproven` (engine_roles_guarantees.md 5.5, `pf_ClaimProofToken()`); every
  mid reply carries `inner_truncated`, `proven` or `unproven`
  (mid_node_runtime.md 4.4b). The master's reply record ends `; token=<t>`.
- **The closing-claim census.** On every clean round the master judges each
  answered block's k = 1 reply by the adjudication's own inequality (5.3.1);
  when none improves the round is a CANDIDATE TERMINAL and every reply is a
  closing claim. A policy block's claim is TI-F's as before. A policy-free
  block's claim whose token is not `proven` has no declared path to settlement,
  so the run ends at the EXISTING unproven terminal: `event=terminal_unsettled`,
  `failRunOnUnsettledClaim()`, `solver.terminal_claim_unsettled` with detail
  `claim=<id>@<round>; cause=unproven; unsettled=<id>@<round>:unproven;
  claim_kind=no_policy; token=<t>`, exit 9 -- never `optimal`. Each such claim
  is also recorded `event=closing_claim_unproven` and counted
  (`m_UnprovenClosingClaims`, which a mid reads for its own token). A block
  under mode `always` certifies at the child, so the token it sends is its
  certifier's.
- **A rider's confirmation is a proof or nothing.** A rider reply that finds
  nothing improving settles the claim only when its token is `proven`; any
  other token leaves the claim unsettled with `cause=unproven`, and TI-F names
  it at the terminal. A refuting (improving) reply is a counterexample whoever
  answered it, as before.
- **A reply is read on the block's own columns, and the origin is a point.**
  The verifier, the pool, the farm, the claims, the riders and the census read
  a reply as the column builder builds it: the block's own columns alone, the
  entries the reply path calls zero left out. A reply whose every own entry is
  zero is the ORIGIN, judged by the same inequality as any point (its reduced
  cost is minus alpha_b, so it improves when alpha_b exceeds the epsilon): a
  `proven` rider that answers an improving origin is a counterexample, not a
  confirmation. A reply with a non-zero value that names no column of the
  master cannot be read, and is no verdict whatever its word: a rider of that
  kind leaves its claim unsettled (`cause=unreadable`), a `proven` first reply
  of that kind does not settle its claim without a rider, and the block's
  failure policy decides its round (`column_build_failed`).
- **A round whose batch holds another improving column is not terminal.** A
  pooled point or an exact re-ask can add an improving column to the round
  after every first reply was read as empty. DIP is about to receive that
  column and will price again: no rider is asked at that round, no settlement
  is stamped, and a rider that would have failed there fails no run.
- **Measured.** negcost-nopolicy (negcost-certify with its guarantees removed,
  10058 forced unproven): `optimal -10` before; after, `status error`, exit 9,
  `claim=10058@3; cause=unproven; claim_kind=no_policy`. negcost-certify: its
  closing claim arrives `token=proven` (the certifier's) and settles, -10.
  THE REACH before this landed: no closing claim of a policy-free block was
  unproven in any of the 25 reference lanes or the 41 solving ladder configs,
  and the certification lanes' assertion lines are byte-identical.
- **`best_effort` (B94, CLOSED by eng1b).** A `best_effort` block's unproven
  closing claim settles the campaign `feasible`, unproven, no bound, no gap,
  exit 10. The leaf carries the declaration on its token (`best_effort`,
  stamped from its own binding when its claim is not proven); the census counts
  it (`event=closing_claim_best_effort`, `m_BestEffortClosingClaims`) instead of
  ending the run, and the terminal names it, `unsettled=<id>@<round>:
  best_effort`. `closingClaimsProven()` is false while one is counted -- the
  word is never a proof -- and a mid clean but for such claims replies
  `best_effort` (`closingClaimsBestEffort()`). Measured: negcost-besteffort
  `error` exit 9, `claim_kind=no_policy` (e31fd93) -> `feasible -10`, unproven,
  exit 10; midbesteffort-d3 the same through the mid 1048; negcost-nopolicy
  unchanged, exit 9.

