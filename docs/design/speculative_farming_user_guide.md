# Speculative farming and proof debt: a user's guide

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the **user-facing** companion to
[`speculative_farming.md`](speculative_farming.md) (the design memo) and
[`rider_timeouts.md`](rider_timeouts.md) (the timeout contract). Those two say
WHY the machinery is shaped as it is. This one says **what you can write in a
problem document, what the runtime will do with it, what you get back, and what
it costs** -- and nothing here is new: every statement is drawn from
`pf_problem_input.schema.json`, the two design memos, or a named pass report.

**A NOTE ON PROVENANCE, because it is the point of this document.** Every
quantitative claim below carries a citation to the in-tree artifact or the pass
report that produced it. Where a number is a property of one fixture rather than
a general law, it says so. **Nothing here is a projection, a benchmark, or an
estimate**; the campaigns that built this machinery recorded measurements, and
this guide repeats them.

**A NOTE ON THIS DOCUMENT'S STRUCTURE, recorded for honesty.** The plan's
section SS10 carries the normative outline for this document, and SS10 **was not
available to the pass that wrote it** (see `fr_pass5`'s report, Deviations). The
eight sections below are therefore a structure chosen by the authoring pass on
the user's explicit instruction, **not** SS10's. A later pass holding SS10
should treat this file's CONTENT as usable and its STRUCTURE as unratified.

---

## 1. WHAT IT IS, AND WHEN TO REACH FOR IT

Column generation asks each block, once per round, for one improving column.
**Speculative farming asks for K of them**, by sending the block K views of its
reduced-cost vector: the true one, and K-1 perturbations of it.

**Proof debt is the other half, and it is about a different question.** When a
block reports "I have no improving column", that is a CLAIM. Some engines can
prove their own claim; many cannot. The runtime's default is to certify every
unproven claim on the spot. A **certification policy** lets you defer some of
that work, and a **certify rider** is the exchange that settles a deferred claim
later.

**Reach for a farm when** your pricing subproblems are cheap relative to the
master solve and to the round trip, so paying for K solves to save a round is a
good trade.

**Reach for a policy when** certification is a material share of your run's
cost, and most of your claims are made at interior rounds where being wrong
costs at most an extra round.

**Do not reach for either to change your answer.** They cannot. Section 6 is the
list of guarantees that hold no matter what you write, and the headline is that
every mode and every farm size returns the same optimum. On the reference
fixture `pfe006` that optimum is `-61.0`, derived by hand four independent ways
before any of this machinery existed (`sf_campaign_close.md` s2.1).

---

## 2. THE FARM: `solver.speculation`

Goes on a **`priceSubproblem`** binding whose engine reports the **`lp`**
capability. Any other role is refused as `solver.speculation_role_incompatible`,
and an engine without `lp` as `solver.speculation_lp_capability_required`. Both
are **document errors that never retire** -- a farm perturbs a reduced-cost
vector, which exists at no other role, and solves the perturbed view as an LP,
which an engine without `lp` cannot answer.

```json
"solver": {
  "engine": "highs",
  "speculation": {
    "columns": 4,
    "perturbation": { "epsilon": 0.2, "seed": 20260815 }
  }
}
```

*(the block as written in `tests/fixtures/pfe006/Pf_e006_farm.problem.json`)*

| Field | Domain | Required? | Meaning |
|---|---|---|---|
| `columns` | integer, **2 to 16** | **yes**, no default | Candidates per block per round, the `k = 1` exchange included. A farm of one is the absence of this block; above 16 is a refusal, not a truncation |
| `perturbation.epsilon` | number, **strictly between 0 and 1** | **yes**, no default | Every coefficient of the reduced-cost vector is scaled by `(1 + epsilon*u)`, `u` uniform on `[-1, 1]`. `0` perturbs nothing; `1` admits a sign flip, which is a different problem rather than a neighboring view of this one |
| `perturbation.seed` | integer >= 0 | no, default `0` | The document-carried seed of the SplitMix64 stream, mixed with the subproblem id, the round index and the exchange index `k` |

*(domains and rationale from `pf_problem_input.schema.json`, `$defs/solverSpeculation`)*

**There is no default farm size, deliberately:** *a farm size the author did not
state is a cost the author did not choose.*

**REPRODUCIBILITY IS A PROPERTY, not an accident.** No `runId`, wall-clock
reading, process id or address enters the PRNG mix. **Two runs of one document
under one seed farm identically** -- which is what makes a farmed run's defect
reproducible.

### 2.1 What actually goes on the wire

Exchange `k = 1` carries the TRUE reduced-cost vector, is **the only exchange
that carries an emptiness claim**, and is byte-identical to the single exchange a
non-farming run issues. Exchanges `k = 2..columns` carry perturbations, and go
**only to blocks that answered `k = 1` with an improving column**.

The farm is **MASTER-DRIVEN and SEQUENTIAL**: exchange `k+1` is issued after
exchange `k` completes. A K-exchange farm is **one round**, not K rounds -- which
every lane proves: no state machine holding a problem refuses a command, **zero**
`state.command_rejected` records outside `st_NONE` on the services' streams (a
record of a machine in `st_NONE`, which holds no problem, and an abort escalation
that names no machine are no such refusal) (`speculative_farming.md` s3.1).

### 2.2 The admission gate

A farmed candidate is admitted when its reduced cost beats **`alpha_b`**, the
block's convexity dual -- **DIP's own admission inequality**, evaluated K times
per round.

This is worth stating because it changed. Through SF2 and SF3 the gate sat at a
conservative **`0`**, because `alpha_b` was not reachable at the batch pricing
hook (`speculative_farming.md` s9, FINDING D5a). It became reachable at SF3 and
the gate moved onto it at **FR4**. The consequence you can observe: a farm now
fires in rounds where the conservative gate declined it, and some of those farms
admit only the `k = 1` column they already had. Section 7 gives the measured
price.

---

## 3. PROOF DEBT: `guarantee.certification.policy`

Goes inside `solver.guarantee`. It refines the guarantee rather than repeating
it: the guarantee says an answer must be certified; the policy says which
certifications happen **inline** and which become tracked **debt**.

```json
"solver": {
  "engine": "highs",
  "guarantee": {
    "requirement": "exact_required",
    "certification": {
      "policy": { "mode": "terminal_only", "seed": 20260816 }
    }
  }
}
```

| `mode` | What it does | Cost on `pfe006` |
|---|---|---|
| `always` | Certifies every unproven claim inline. **Semantically identical to the whole block being absent** | **5** certifications |
| `terminal_only` | Skips every inline certification, stamps a debt event per skip, settles at the candidate-terminal interception | **2** certifications |
| `sampled` | Certifies each unproven claim with probability `sampleRate` | **4** at `sampleRate` 0.5 |

*(mode semantics from `pf_problem_input.schema.json`, `$defs/solverCertification`;
costs **MEASURED (SF3)**, `speculative_farming.md` s5.5)*

`mode` is **required with no default**, because each mode is a different cost and
none of them is the obvious one. `sampleRate` lies in `(0, 1]` and is required
**exactly when** `mode` is `sampled`, refused beside any other mode.

**`terminal_only` buys the whole guarantee for two certifications instead of
five**, on a fixture with six rounds and one terminal round -- and that ratio is
not a property of the fixture. The terminal invariant is load-bearing at exactly
ONE round of any run, so **the saving grows with the round count**, which is the
case a real column-generation run is always in.

### 3.1 Residual debt is reported, not hidden

`terminal_only` on `pfe006` leaves **3** interior claims unsettled, and the
runtime NAMES them:

```
residual_debt=3   residual named: 10058@3,10058@4,10058@5
```

**This is not a gap.** Those are claims the run never acted on: child A said
"nothing" at round 3 and the run continued, because child B still had columns.
An interior claim that is wrong costs at most an extra round; **only a TERMINAL
claim that is wrong costs the answer.** The debt is reported and named precisely
so a reader can see which claims were taken on trust, rather than being handed a
number that sounds like a defect and is not one
(`speculative_farming.md` s5.5).

---

## 4. RIDER TIMEOUTS: `guarantee.certification.riderTimeout`

A **certify rider** is the exchange that settles a deferred claim. `riderTimeout`
is its timeout contract: how long the master waits, how many times it re-issues,
and what it does when the retries are spent.

**It is legal ONLY beside a DEFERRING policy mode** -- `terminal_only` or
`sampled` -- because only those modes issue riders at all. Beside `always`, or
in a certification block with no policy mode, or with no certification block at
all, it is refused as `solver.rider_timeout_pairing`: a document error that never
retires.

```json
"certification": {
  "policy": { "mode": "terminal_only", "seed": 20260816 },
  "riderTimeout": {
    "deadlineSeconds": 5.0,
    "retries": 2,
    "onExhaustion": "fail_run"
  }
}
```

*(the block as written in `tests/fixtures/pfe006/Pf_e006_rider_fail.problem.json`)*

| Field | Domain | Required? | Meaning |
|---|---|---|---|
| `deadlineSeconds` | number **> 0** | **yes**, no default | How long the master waits for one rider reply |
| `retries` | **nonnegative INTEGER** | **yes**, no default | How many times the rider is re-issued after an expiry. `0` means the first deadline is also the last |
| `onExhaustion` | `fail_run` \| `degrade` | **yes**, no default | What happens once the deadline expired and every retry is spent |

All three are required with no defaults, on the same ground `mode` is: **a
timeout contract the author did not state is a cost the author did not choose.**
Out-of-domain values are refused as `solver.rider_timeout_domain`.

### 4.1 The deadline you get is not always the deadline you wrote

The wait is **`min(deadlineSeconds, PF_SUBPROB_REPLY_TIMEOUT_SECONDS)`**, rounded
**UP** to whole seconds.

* The reply timeout (default **600s**) is a **deployment-wide ceiling**. A
  document may ask to wait LESS than the deployment allows and **may not ask to
  wait more** -- the ceiling is not the document's to raise.
* Rounding is **up**, never down: a deadline shortened by rounding would
  manufacture timeouts you never asked for, and that is the one direction a
  detector must not err in.

**MEASURED (FR3b)** at `wait_seconds=5` against `reply_timeout_seconds=600` on
two lanes and `15` against `600` on the third
(`fr_pass3b_20260816T105445Z.md` s6.1). Both values appear in the failure record
as `deadline_seconds` (used) and `deadline_document` (as written), because after
the `min` and the round-up they can differ.

### 4.2 What a retry actually is

Each re-issue goes out at a **FRESH exchange iteration**, so every attempt is a
genuinely new exchange the child's monotonic stale-price guard cannot drop. That
is the difference between a rider retry and an ordinary reply-timeout retry,
which the failure policy correctly refuses. A `pricingDiag` phase
`rider_reissue` records each one.

### 4.3 `onExhaustion`, and the one rule that outranks it

**`fail_run` is ACCEPTED AND ACTS as of FR3b.** It ends the run with a named
error in the results envelope, a nonzero application exit, and the unsettled
claim NAMED:

```
app exit: 9        (exit_ServiceFailure)
envelope status:   error
envelope error:    code=solver.rider_timeout_exhausted
                   scope=subproblem:10058
                   detail=... claim_kind=terminal_skip; deadline_seconds=5; retries=2;
                          attempts=3; peer_state=process_alive; claim=unsettled
```

*(**MEASURED (FR3b)**, lane `pfe006-rider-fail`)*

**`degrade` is STILL REFUSED**, as `solver.rider_timeout_not_executed`. Mid-run
substitution on the failure-response machinery is the work behind it, nothing in
this build can do it, and **no pass is scheduled** -- the refusal says so in
those words rather than inventing a date (`fr_campaign_schema.md` s2.7.3).

> **THE FAIL-LOUD RULE, which binds every value this field will ever carry:**
> **no option of `onExhaustion` may treat a timeout as a certification. Silence
> is not proof.**

That is not a preference. Section 6 gives the three structural reasons it cannot
be violated even by a future value.

### 4.4 Omitting the block

**Default: ABSENT**, which is today's behavior unchanged -- the master waits one
full reply deadline and, if no reply arrives, leaves the claim unsettled. The
absent semantics are **byte-exact**, and the proof is not an argument: the three
policy-carrying lanes that issue riders and carry no timeout block are
byte-stable across the relink that landed the feature
(`fr_pass3b` s6.5).

---

## 5. WHAT YOU GET BACK

**All of it goes to the PF_LOG structured stderr stream. Not one byte goes to
stdout**, which is a harness-parsed path.

**The farm stamp** -- one per block per round:

```
{ engine, K, K_effective, proposed, distinct, admitted,
  rejected_nonimproving, rejected_cost }
```

| Field | Meaning |
|---|---|
| `engine` | the engine the module's document binds for the block (its `engine` attribute), or `unknown` where it names none -- not reported by the solver (`speculative_farming.md` section 3.2) |
| `K` / `K_effective` | the farm size asked for / the exchanges actually issued |
| `proposed` / `distinct` / `admitted` | candidates received (`k = 1` included) / survivors of the (support, values) hash / `DecompVar`s built |
| `rejected_nonimproving` | benign |
| `rejected_cost` | always 0 in this build: `SUBPROB_SOLUTION` carries no child reduced-cost claim to compare |

The engine stamp identifies the document's binding; it does not establish
which engine actually ran. A zero `rejected_cost` is not evidence that the
child's arithmetic agrees with the master's: no child cost is transmitted.

`proposed >= distinct >= admitted + rejected_*` holds by construction. All six
counts are emitted rather than the two a reader usually wants, because a stamp
violating the identity is a defect in the counter and you want to see it.
*(`speculative_farming.md` s6; lanes additionally print `rejected_malformed`.)*

**The certification events** -- one per decision: `certified`, `sampled_skip`,
`terminal_skip`, `rider_certify`, `audit_fail`, `terminal_settle`. Each carries
`proof_debt`, the running count of unsettled claims at the moment it was
emitted, so the debt is legible at every point in the log.

**Six event names rather than a `certified: true|false` flag**, because
`certified`, `sampled_skip` and `terminal_skip` are three different reasons for
the same outcome, and the difference between them is the difference between a
policy working as configured and a policy nobody meant to set.

**The settlement ledger**, at the terminal interception:

```
claims=5 certified_inline=0 skipped=5 certified_at_terminal=2
audit_failures=0 escalated=0 residual_debt=3
```

`audit_settled` is a separate addend as of **FR2**: the certified total used to
quietly sum claims certified cleanly with claims that settled only because an
escalation audited them. It now reports both, so you can see which is which
(`fr_pass2_20260816T061732Z.md` s2.5).

**The failure record**, one line per rider expiry, on the timeout path only:

```
event=rider_timeout; block=1; subproblem_service_id=10058; round=6;
exchange_iteration=14; claim_kind=terminal_skip; deadline_seconds=5;
deadline_document=5; attempt=0; retries=2; elapsed_ms=5000;
last_reply_seen=1; last_reply_round=6; last_reply_iteration=12;
last_reply_age_ms=5002; others_answered=1; others_total=1;
peer_state=process_alive; evidence_source=endpoint_presence;
peers_present=2; peers_ever_present=2; response=retried
```

Two properties worth knowing when you read one:

* **It is TRANSPORT-NEUTRAL, and asserted so.** No DDS noun appears in any value
  or in the message text; `evidence_source` names WHAT WAS OBSERVED, not the
  call that observed it. All three rider lanes grep the record for transport
  nouns and FAIL on a hit.
* **"Not measured" is never fabricated.** `last_reply_seen=0` with
  `last_reply_age_ms=-1` is what a child that has never answered produces -- a
  zero age would read as "just now".

---

## 6. THE GUARANTEES THAT HOLD NO MATTER WHAT YOU CONFIGURE

These are the statements you can rely on without reading any of the above.

**1. No run converges on an unproven, uncertified claim.** The master intercepts
the candidate-terminal round and settles every outstanding claim before
returning empty. This is **structural and cannot be configured away**; no
combination of policy values switches it off
(`speculative_farming.md` s5.3).

**2. The policy decides WHEN a claim is checked, never WHAT the answer is.**
Every mode returns the same optimum -- `-61.0` on `pfe006`, the same value the
no-policy lane reaches. **MEASURED** on every CPU lane, **RECORDED** on both GPU
twins.

**3. A timeout can never certify anything.** Three independent structural
reasons, any one of which is sufficient (`fr_pass3b` s6.4):

* **No assignment exists on the path.** Every statement that settles a claim is
  downstream of a `Filled` wait AND a successful solution read. The timeout path
  reaches none of them. **The action space at an expiry has exactly two members,
  RETRY and END.**
* **The settlement stamp cannot fire.** A timed-out claim is still `skipped`, so
  no `terminal_settle` is emitted and no round holding it can return empty.
* **The response cannot reach a claim.** The fail-run entry point has no access
  to the claim type at all. *The response half of the contract is not trusted to
  behave; it is simply not given the ability to misbehave.*

And it is **measured, not only argued**: all three rider lanes assert that no
`terminal_settle` exists and that no timed-out claim was certified by anything.

**4. A farmed exchange and a rider are ORDINARY reduced-costs cycles.** No new
solver state and no new transition:
`tests/fixtures/pf_solver_state_transitions.csv` is unmoved at **76 rows** across
both campaigns, and every lane measures **zero** `state.command_rejected`
records of a machine holding a problem (outside `st_NONE`) on the services'
streams.

**5. The wire vocabulary is TWO words.** `SUBPROB_SOLUTION.retCode.value` carries
`proven` or `unproven` and nothing else, ever. A reply carries what the child
KNOWS -- whether its own engine proved its own claim -- and not decisions the
master makes and the child cannot see. `Messenger.idl` is **byte-untouched**
across both campaigns (`sf_campaign_close.md` s4.4).

**6. The test hooks are ONE-DIRECTIONAL.** `PF_PRICING_FORCE_UNPROVEN`,
`PF_PRICING_FORCE_FALSE_EMPTY` and `PF_PRICING_FORCE_RIDER_STALL` can only make
the system do LESS. None can force `proven`, manufacture a certification,
suppress the terminal interception, or make a timeout settle anything. **The
worst a hook can do to this build is fail a run loudly.**

---

## 7. WHAT IT COSTS, AND WHAT IT SAVES -- THE MEASURED NUMBERS

**Everything in this section is a measurement on the reference fixture
`pfe006`.** It is a small, hand-derived fixture chosen so every number is
checkable, not a benchmark. **Do not read these as performance projections.**

### 7.1 Rounds

| Fixture / engine | K = 1 | K = 4 | Source |
|---|---|---|---|
| `pfe006`, both children on `highs` | **6** | **5** | **MEASURED (SF2, SF3)**, lanes `pfe006-k1`, `pfe006-farm` |
| `pfe006`, both children on `cuopt` | **6** | **5** | **RECORDED (GPU)**, twins `pfe006-debt-cuopt`, `pfe006-farm-cuopt` |
| optimum, every row | `-61.0` | `-61.0` | **PROVEN-BY-HAND (SF1)**, four routes |

**The farm saves one round of six on this fixture.**

### 7.2 Certifications

`always` **5**, `terminal_only` **2**, `sampled` p=0.5 **4** -- and **the
guarantee is identical in all three rows** (`speculative_farming.md` s5.5).

### 7.3 The price of the `alpha_b` gate

Moving the gate from the conservative `0` to `alpha_b` takes `pfe006-farm` from
**3 to 6** farm stamps and from **9 published / 9 answered** farmed exchanges to
**18 / 18**. The three added farms admit exactly one column each -- the `k = 1`
column they already had.

**So 9 of the 18 farmed exchanges buy nothing on this fixture.** That is the
honest price of matching DIP's own admission inequality, recorded rather than
defended: the objective, the round count, the counter identities, the engine
identity and the provenance are **byte-identical** across the change
(`fr_pass4b_20260816T144048Z.md` s13).

**Detecting inert farms in advance and declining them is an open research
question**, and it is a better question than the one that produced the gate. It
is item 5 of the FR open ledger (`fr_campaign_close.md` s3).

### 7.4 The result that says `alpha_b` is the right quantity

`alpha_b` is a dual of the **master's** restricted master problem, so it must not
depend on which engine solves the **child** subproblems. Swapping `highs` for
`cuopt` on an RTX 5090 moves **nothing**: the same six stamps, the same six
thresholds to six significant figures (`0.5`, `0.75`, `1`, `7`, `7`,
`-0.333333`), the same schedule. **A falsifiable prediction that failed to
falsify** (`fr_pass4b` s9.4).

---

## 8. BOUNDARIES: WHAT IS OPEN, WHAT IS NOT, AND WHERE TO GO NEXT

### 8.1 What this documentation covers

**The MECHANISM, the SCHEMAS and the EMISSION are open and fully specified
in-tree**, and this guide is a reading of them:

* the **mechanism** -- `speculative_farming.md` and `rider_timeouts.md`;
* the **schemas** -- `pf_problem_input.schema.json`, whose `$defs` descriptions
  are normative and carry the rationale for every domain;
* the **emission** -- the stamps, events, ledger and failure record of section 5,
  every field named and its meaning stated.

Anything you need to write a document, run it, and read what comes back is in
those three places.

### 8.2 What this documentation does NOT cover

**CALIBRATION is out of scope**: choosing `columns`, `epsilon`, `sampleRate` or
`deadlineSeconds` for YOUR model is not addressed here, and **no such guidance is
derivable from the in-tree sources**. Section 7's numbers are measurements on one
small hand-derived fixture and are **not** tuning advice. This guide deliberately
offers no heuristic for those values rather than inventing one.

*(Scope note, recorded honestly: the pass that wrote this file was directed to
mark the open/proprietary boundary and to place calibration tooling outside it.
That tooling is named in the plan and **has no in-tree artifact this document can
cite**, so it is described here only as "out of scope" and is not characterized
further. A later pass holding the plan should sharpen this subsection.)*

### 8.3 Known limits, stated plainly

* **An ABRUPT peer departure is not observable** on the surface the evidence seam
  is permitted to use. An ORDERLY one is. A liveliness lease would buy the
  difference and was DEFERRED, because `LIVELINESS` is a REQUESTED/OFFERED QoS
  and an incompatible pair does not degrade -- **it fails to MATCH**, reaching
  every child endpoint in the deployment. **The deferral costs no conclusion:** a
  lease could only ever have improved the RESPONSE, and fail-fast is still a
  timeout and never a certification (`fr_pass3b` s8.5, s8.6).
* **`peerState` is BEST-EFFORT** and is the one field of the failure record
  marked so. It changes what the response DOES -- how many attempts are spent --
  and **never what the run CONCLUDES**.
* **Interior claims cannot be settled on request.** A claim skipped at an
  interior round is settled only if a later round happens to make it terminal.
  Correct under the terminal invariant, but a run where interior claims matter
  has no way to ask for them (SF open ledger item 8).
* **The child's `no_improving_column` stamp still compares against ZERO** while
  the master adjudicates against `alpha`. A conservative over-approximation --
  the safe direction -- and documented rather than latent (SF open ledger item 4).

### 8.4 Deliberately out of v1's scope

Each for a stated reason, not for lack of interest
(`speculative_farming.md` s7): asynchronous mid-round admission (the published
prior art is **Basso & Ceselli, C&OR 2022**); GPU-batched K in one API call;
child-side multi-column replies (an IDL-era item); certify-what-you-execute
horizon semantics; feasibility leases; disturbance cones as a principled
replacement for the scalar `epsilon`; elastic decomposition; per-column
feasibility re-audit; and results-plane schema changes.

### 8.5 Where to go next

| You want | Read |
|---|---|
| why the machinery is shaped this way | [`speculative_farming.md`](speculative_farming.md) |
| the timeout contract in full | [`rider_timeouts.md`](rider_timeouts.md) |
| what each campaign measured, with marks | [`sf_campaign_close.md`](sf_campaign_close.md), [`fr_campaign_close.md`](fr_campaign_close.md) |
| what was refused, and what would retire it | [`sf_campaign_schema.md`](sf_campaign_schema.md), [`fr_campaign_schema.md`](fr_campaign_schema.md) |
| a worked document to copy | `tests/fixtures/pfe006/*.problem.json` |
| the relation to the published literature | `sf_campaign_close.md` s3, `fr_campaign_close.md` s4 |

**And the discipline behind every number in this guide, in one line:** an ORACLE
that a runtime disagrees with is a FINDING to stop on with both numbers, and an
assertion adjusted to fit a runtime is a fabrication.
