# The Speculative Farming campaign: CLOSE

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the closing record of the Speculative Farming (SF) campaign. It is the
successor to [`we_campaign_close.md`](we_campaign_close.md), which is FINAL and
untouched. The ledger this campaign retired from is
[`sf_campaign_schema.md`](sf_campaign_schema.md); the design memo it built
against is [`speculative_farming.md`](speculative_farming.md). Neither is edited
here -- this file cites them.

**EVERY CLAIM IN THIS MEMO CARRIES A MARK, and the marks mean exactly this:**

| Mark | Meaning |
|---|---|
| **PROVEN-BY-HAND** | derived on paper, before the machinery existed, and reproducible from the derivation alone |
| **MEASURED (SFn)** | read off a green lane in pass SFn and recorded in that pass's report |
| **RECORDED (SF4, GPU)** | measured for the first time in the close pass, on a real device, and asserted by nobody |

A claim with no mark is a statement about what this campaign DID, not about what
it found.

---

## 1. CAMPAIGN SUMMARY

| Pass | Commit | Lands |
|---|---|---|
| **SF0** | `81290d9` | the contract |
| **SF1** | `8b511d9` | the mathematics, the pure helpers, the fixture |
| **SF2** | `63d4897` | the column farm; retires **S1** |
| **SF3** | `59b4985` | proof debt and escalation; retires **S2** and **S3** |
| **SF4** | *this pass, pending* | the campaign close; retires **nothing** |

**SF0 -- THE CONTRACT (`81290d9`).** `solver.speculation` and
`solver.guarantee.certification.policy` became spellable and validated, and
every executable form of both was refused by a ratchet entry that named the pass
which would retire it and the lane that would earn it. The pass changed **zero
runtime behavior**, and the property that makes that structural rather than
empirical is the NO-CARRIAGE RULE: the two blocks landed in the schema and the
validator and nowhere else -- no struct member, no canonicalization, no
emission. The one accepted form, `mode: always`, is by definition semantically
identical to the block being absent, and SF0 pinned that identity in BYTES:
`certificationAlwaysIsAccepted()` asserts that a document carrying it
canonicalizes to the identical `contentHash` as the same document without it.
That pin outlived the pass that wrote it and went on to decide SF3's emission
rule.

**SF1 -- THE MATHEMATICS AND THE FIXTURE (`8b511d9`).** `pfe006` was authored,
hand-solved end to end, and dry-run validated, and no lane ran it. The optimum
`z* = -61` was derived twice by independent routes -- the full undecomposed LP
through its Lagrangian dual, and the Dantzig-Wolfe trace -- and confirmed by
three vendored engines (clp, cbc, SYMPHONY). The baseline round count `R1 = 6`
was derived from the trace. `pf_SpeculationPrng.h` and `pf_ColumnVerifier.h`
landed with golden units (38 and 54 checks). The fixture's instance was SHAPED
rather than sampled: the ten objective coefficients sum to exactly zero so that
DIP's `generateInitVars()` perturbation is exactly zero and the initial
restricted master is hand-derivable rather than dependent on `rand()`.

**SF2 -- THE COLUMN FARM (`63d4897`).** The master-driven K-exchange loop landed
in 676 insertions and **zero deletions** in `pf_DecompApp.cpp`, wrapping the DIP
mathematics rather than modifying it. Ratchet entry **S1** was retired by lane
`pfe006-farm`, in the order the standing order specifies: the lane and the
document first, the refusal observed blocking with `pf_App` exit 4, and only
then the flip -- as an acceptance with the old refusal kept verbatim beside it.
The pass also produced the campaign's most consequential negative result,
FINDING D5a: the block's convexity dual `alpha` is neither a parameter of DIP's
batch pricing hook nor reachable from it, so the farm's admission gate was
placed at the conservative threshold 0 and the finding was recorded with the
vendor's own declaration quoted.

**SF3 -- PROOF DEBT AND ESCALATION (`59b4985`).** 730 insertions and **zero
deletions** in `pf_DecompApp.cpp`. The pass took the route out of D5a that SF2
had recorded: `alpha` is now captured by overriding
`pf_DecompApp::getDualForGenerateVars()`, a vendor virtual that DIP already
calls with the round's master dual vector immediately before the batch pre-hook
-- so the capture cost **no vendor edit**, and the adjudication became
byte-equal to DIP's own admission inequality. On that foundation the pass built
the debt ledger, the three policy modes, candidate-terminal interception, audit
failure, run-remainder escalation and the settlement stamp. Entries **S2** and
**S3** were retired by lanes `pfe006-debt`, `pfe006-sampled` and
`pfe006-escalate`, both refusals observed blocking first. The proof token landed
as **two** wire words rather than SF2's seven reserved spellings, and that is a
correction to the registry rather than a shortfall: five of the seven turned out
to be decisions the MASTER makes and the CHILD cannot see.

**SF4 -- THE CLOSE (*this pass*).** Retires nothing; the ratchet's story was
already told. It runs the two gated cuOpt twins, discharges SF3's Deviation 7,
lands this memo, stamps the ledger FINAL, and proves by the full 31-invocation
closing matrix that none of it moved an inherited byte. It edits **no source
file** -- no `.cpp`, no `.h`, no `.idl`, no schema, no CMake -- and it relinks
nothing.

**THE TAG CEREMONY.** The campaign closes under the tag **`sf-complete-v1`**, to
be applied by the human ceremony on the merged base, exactly as
`we-complete-v1` and `capex-complete-v1` were applied before it. No pass of this
campaign applies it, and this memo does not assume it exists.

---

## 2. MEASUREMENTS

### 2.1 Rounds: K = 1 against K = 4

| Fixture / engine | K = 1 | K = 4 | Mark |
|---|---|---|---|
| `pfe006`, both children on **highs** | **6** rounds | **5** rounds | **MEASURED (SF2, SF3)** -- lanes `pfe006-k1` and `pfe006-farm` |
| `pfe006`, both children on **cuopt** | **6** rounds | **5** rounds | **RECORDED (SF4, GPU)** -- lanes `pfe006-debt-cuopt` and `pfe006-farm-cuopt` |
| the same optimum in every row | `-61.0` | `-61.0` | **PROVEN-BY-HAND (SF1)**, four independent routes; **MEASURED** on every CPU lane; **RECORDED (SF4, GPU)** on both twins |

`R1 = 6` and `z* = -61` were **PROVEN-BY-HAND (SF1)** before the exchange loop
existed. The saved round is the (c) perturbation argument executing: child B's
option `b3` enters the restricted master at round 2 instead of round 4 because
two of the three perturbed views of round 2 make it optimal where the true view
makes `b2` optimal.

**THE GPU ROUND COUNTS ARE RECORDED, NOT ASSERTED.** Both twins bound rounds
only by liveness (`1 <= rounds <= 12`). That they landed on the CPU figures
exactly is a finding of this pass, not a requirement it imposed.

### 2.2 Certification solves by policy, on `pfe006`

Five unproven emptiness claims arise (child A at rounds 3, 4, 5 and 6; child B
at round 6). Mode `always` -- which is this runtime's behavior with no policy
at all -- certifies every one of them inline. That is the baseline.

| Mode | Certifications SPENT | Where | Debt left | Guarantee | Mark |
|---|---|---|---|---|---|
| `always` | **5** | all five inline | 0 | full | **MEASURED (SF3)** |
| `terminal_only` | **2** | **0** inline + **2** at the interception | **3** interior, NAMED | **identical** | **MEASURED (SF3)**, lane `pfe006-debt` |
| `sampled` p=0.5 | **4** | **3** inline + **1** at the interception | **1** interior, NAMED | **identical** | **MEASURED (SF3)**, lane `pfe006-sampled` |
| `terminal_only` on **cuopt**, NO hook | **2** | **0** inline + **2** at the interception | **3** interior, NAMED | **identical** | **RECORDED (SF4, GPU)**, lane `pfe006-debt-cuopt` |

`terminal_only` buys the whole guarantee for two certifications instead of five.
That ratio is not a property of this fixture: the terminal invariant is
load-bearing at exactly ONE round of any run, so the saving grows with the round
count -- which is the case a real column-generation run is always in.

### 2.3 THE RESULT THIS CAMPAIGN CLOSES ON

**Every proof-debt lane before SF4 SIMULATED its own premise, and the fourth
one did not.** `highs` answers `caps().proofStatuses` TRUE, so on that engine
every emptiness claim is proven by the engine that made it, nothing would ever
be ledgered, and the ledger would have nothing to hold. All three SF3 lanes
therefore carry `PF_PRICING_FORCE_UNPROVEN=1` and MANUFACTURE the unproven state
their claims must be in. The mechanism was proved; the premise was a test hook.

`cuopt` answers `caps().proofStatuses` FALSE. Lane `pfe006-debt-cuopt` runs the
same policy on the same fixture with **no hook set and none permitted** -- its
assert script refuses to pass with one -- so every claim in its ledger is debt a
real engine really incurred.

**The settlement stamp it produced, verbatim** -- **RECORDED (SF4, GPU)**:

```
event=terminal_settle; round=6; claims=5; certified_inline=0; skipped=5;
certified_at_terminal=2; audit_failures=0; escalated=0; residual_debt=3;
residual=10058@3,10058@4,10058@5
```

**That is byte-for-byte the settlement `pfe006-debt` produces on highs under the
hook** -- **MEASURED (SF3)**. Five claims at the same five block-rounds, none
certified inline, two settled at the interception, three interior claims left
and NAMED. The hook was a faithful simulation of a property this campaign could
not otherwise reach, and the first engine that has the property for real agrees
with it exactly. **`proven_empty` events: 0** -- no reply carried the `proven`
token, which is the direct evidence that the claims were unproven on their own
merits rather than by decree.

**The certifying solves are visible on the children** -- **RECORDED (SF4,
GPU)**: 14 `engine=cuopt; role=price_subproblem_lp` solves, seven per child, all
`status=optimal`; and exactly **2** `engine=symphony; role=price_subproblem_lp`
solves, one per child, each accounted for by one referral record reading

```
candidate_engine=cuopt; certifying_engine=symphony;
trigger=no_improving_column_unproven; outcome=certified_no_improving_column
```

Two riders, two certifying solves, `certified_at_terminal = 2`. The three
numbers are the same event counted at three layers.

### 2.4 The farm on a GPU

**RECORDED (SF4, GPU)**, lane `pfe006-farm-cuopt` -- three farm stamps, in the
stamp's own field order `id round K K_eff proposed distinct admitted rej_ni
rej_cost rej_mal`:

```
10058 2 4 4 4 1 1 0 0 0
10048 2 4 4 4 2 2 0 0 0
10048 4 4 4 4 1 1 0 0 0
```

with 9 farmed exchanges published and 9 answered, 5 pricing rounds, and `-61.0`.

**These are the CPU stamps exactly** -- **MEASURED (SF2)** and **PROVEN-BY-HAND
(SF1)** for the two round-2 rows, which section 5 of the fixture README derived
before the loop existed: child A proposes 4, gets 1 distinct, admits 1 -- the
farm that gains nothing, because A's true round-2 vector has exactly one
negative entry and multiplication by `(1 + 0.2u) > 0` preserves sign; child B
proposes 4, gets 2 distinct, admits 2 -- the farm that pays, with `b3` admitted
beside `b2` on its own recomputed merits.

**AND THE LANE ASSERTS NONE OF IT.** A different LP engine may lawfully return a
different optimal vertex of the same face, and on this fixture several options
tie; which one cuopt hands back would lawfully change which perturbed columns
are distinct. The twin asserts the objective, the engine identity, `K = 4` on
every stamp, `rejected_cost == 0`, `rejected_malformed == 0` and the counter
identities -- and RECORDS the schedule. That the schedule came back identical is
a finding, and it would have been reported just as plainly had it not.

### 2.5 Escalation, as MEASURED CONSTANTS -- explicitly NON-NORMATIVE

The sequence below was **MEASURED (SF3)** once, on lane `pfe006-escalate`, under
`PF_PRICING_FORCE_FALSE_EMPTY=10058` making child A's claims false on every
round it had something to say. **It is reproduced here as a record and was never
promoted to a lane assertion**, because a manufactured lie changes every
subsequent dual and no honest table for it exists to assert against. The lane
itself asserts THEOREMS only.

```
RECORDED -- pricing rounds observed: 5

--- every certification event ---
        10058 1 sampled_skip
        10058 2 certified_inline
        10058 2 audit_fail
        10058 3 certified_inline
        10058 4 certified_inline
        10048 5 certified_inline
        10058 5 certified_inline

--- every draw emitted ---
        block=10058; round=1; event=sampled_skip;     draw=0.66452029811901658
        block=10058; round=2; event=certified_inline; draw=0.086570784744585239

--- the settlement stamp ---
event=terminal_settle; round=5; claims=6; certified_inline=5; skipped=1;
certified_at_terminal=0; audit_failures=1; escalated=1; residual_debt=1;
residual=10058@1
```

**Two things it shows, neither asserted from a table.** (1) **ESCALATION WORKS,
VISIBLY**: only two draws appear in the whole run, at rounds 1 and 2. After the
`audit_fail` at round 2 the events at rounds 3, 4 and 5 are all
`certified_inline` and **not one carries a `draw=` field**, because the policy
stopped being consulted. (2) **THE INVARIANT HELD UNDER A LIE**: child A's
improving column was suppressed on every round it found one -- the hook fired
five times -- and the run still reached **-61**, the same optimum `pfe006-k1`
reaches with no policy at all. The certifier supplied the column the liar
withheld. Child B is the control: it tells the truth throughout and no audit
failure is attributed to it.

### 2.6 Wall times per lane

| Lane | Engine | Wall | Mark |
|---|---|---|---|
| `pfe006-k1` | highs | **5s** | **MEASURED (SF4 baseline)** |
| `pfe006-farm` | highs | **5s** | **MEASURED (SF4 baseline)** |
| `pfe006-debt` | highs | **6s** | **MEASURED (SF4 baseline)** |
| `pfe006-sampled` | highs | **5s** | **MEASURED (SF4 baseline)** |
| `pfe006-escalate` | highs | **6s** | **MEASURED (SF4 baseline)** |
| `pfe006-farm-cuopt` | **cuopt** | **6s** | **RECORDED (SF4, GPU)** |
| `pfe006-debt-cuopt` | **cuopt** | **6s** | **RECORDED (SF4, GPU)** |
| `cuopt-smoke` | cuopt/highs/clp | **16s / 17s** | **RECORDED (SF4, GPU)**, both ends of the pass |
| `cuopt-roles-smoke` | cuopt/symphony | **6s / 5s** | **RECORDED (SF4, GPU)**, both ends of the pass |

Readings that differ by exactly 1s between two runs of the same lane are
REPORTED rather than smoothed, and the standing byte-stability basis excludes
the elapsed reading for exactly this reason: both `cuopt-smoke` runs are
normalized-byte-identical (`0d0f6ab2019680dc`) and so are both
`cuopt-roles-smoke` runs (`3f8342754efa5e7e`), across a 1s difference in the
wall clock.

**NO PERFORMANCE CLAIM IS MADE, AND NONE SHOULD BE READ INTO THIS TABLE.** These
are six-process DDS constellations on a ten-column fixture; the elapsed reading
is dominated by process startup, discovery and teardown, and the standing
byte-stability basis EXCLUDES it for exactly that reason. The per-solve engine
stamps are the only timing this campaign measured that is about arithmetic at
all, and a ten-column LP is far below the size at which a GPU engine has
anything to offer. This campaign measured what a decomposition ASKS an engine,
not how fast the engine answers.

### 2.7 THE DEADLINE NOTE -- one open question, two passes found it

SF2's Follow-up 9 and SF3's Follow-up 6 are the same question reached from two
directions, and they are folded here rather than carried separately.

A farmed exchange that never receives its reply, and a rider that never receives
its reply, each cost a full **600s** reply deadline. The farmed case is benign:
a farm is speculative by construction, so a lost farmed exchange costs latency
and nothing else. The rider case is **load-bearing** -- a rider that times out
leaves its claim unsettled, and the round is then not allowed to settle, which
is the safe behavior and is also a full deadline spent at a terminal round.

**NO LANE IN THIS CAMPAIGN HAS EXERCISED A TIMEOUT.** Every farmed exchange and
every rider in every lane, on both engines, was answered -- 9 of 9 farmed
exchanges on the farm twin, 2 of 2 riders on the debt twin, and the same on
every CPU lane. So the timeout path is CODE THAT HAS NEVER RUN under this
campaign's evidence, and it is recorded here as an open question with **no code
change made**: this pass edits no source, and a path this campaign never
exercised is not a path it may silently redesign at its close.

---

## 3. RELATION TO THE LITERATURE

**The citation seed, reproduced verbatim as this section's spine:**

> known and cited, not claimed: multiple columns per iteration
> (Luebbecke & Desrosiers 2005, survey anchor); pricing against
> modified duals -- the stabilization literature (du Merle,
> Villeneuve, Desrosiers & Hansen 1999; Wentges smoothing; Pessoa,
> Sadykov, Uchoa & Vanderbeck automatic smoothing); dual-neighborhood
> sampling for diverse columns -- Interior Point Stabilization
> (Rousseau, Gendreau & Feillet, ORL 2007), the nearest published
> cousin; heuristic-pricing-plus-exact-verification as classical
> branch-and-price engineering (the `always` mode's ancestor);
> asynchronous column generation (Basso & Ceselli, C&OR 2022) as the
> v2 roadmap's prior art, deliberately not built in v1; the GPU-CG
> intersection to date concerns making the LP solve fast (cuPDLP
> lineage; batch-capable implementations such as MPAX), not what a
> decomposition should ask K times per round. The claim: not a new
> mathematical idea -- the correct selection from a known family for
> a seam where every alternative is unavailable, and the first
> systems realization with a trust boundary (proof debt, riders,
> escalation) making the guarantees non-vacuous.

**Where the measured artifact sits against that seed.** Every mathematical move
this campaign makes is in the seed above, and none of them is claimed as new:
asking a block for several columns per iteration is the survey's own opening
observation; perturbing the dual vector a block prices against is what the
stabilization line has done since du Merle; drawing several perturbed vectors
from a neighbourhood of the true dual to obtain diverse columns is Interior
Point Stabilization's idea almost exactly, which is why that paper is named here
as the nearest published cousin rather than as background; and pricing
heuristically then verifying exactly is branch-and-price engineering old enough
that this runtime's `always` mode is its direct descendant. What this campaign
selected from that family was fixed by a seam rather than by a preference -- a
distributed decomposition in which the master holds the ledger and the blocks
are separate processes behind a wire, where an asynchronous scheme (Basso &
Ceselli) would have required a different execution model than v1 has, and where
the GPU work to date is aimed at a different question entirely: cuPDLP and
batch-capable implementations such as MPAX make the LP solve fast, and this
campaign's measurements are about what a decomposition should ASK K times per
round, which is upstream of how quickly each ask is answered. **What is new here
is systems work, not mathematics**: a trust boundary drawn between a block that
claims and a master that adjudicates, with the claim carried on the wire as a
proof token, the unproven ones ledgered as debt, riders issued to settle them,
a terminal invariant that no policy value can switch off, and escalation when a
claim turns out to be false. Those are the parts that make the guarantee
non-vacuous, and they are the parts a paper about column selection does not
have to have. The campaign's closing measurement is exactly of that boundary and
not of the mathematics: a policy whose premise had been simulated by a test hook
on three lanes was run against an engine that has the premise for real, and the
ledger came back identical.

---

## 4. INVENTORY RECONCILIATION

### 4.1 Lane, document, assert script, ledger row -- NO ORPHANS

| Lane | Document | Assert script | Ledger row | Status |
|---|---|---|---|---|
| `pfe006-k1` | `Pf_e006.problem.json` | `assert_pfe006_k1.sh` | s2.7.1 (fixture, SF1) | the BASELINE; retires nothing |
| `pfe006-farm` | `Pf_e006_farm.problem.json` | `assert_pfe006_farm.sh` | **S1**, s2.3 | earned the S1 retirement at SF2 |
| `pfe006-debt` | `Pf_e006_debt.problem.json` | `assert_pfe006_debt.sh` | **S2**, s2.3 | earned the S2 retirement at SF3 |
| `pfe006-sampled` | `Pf_e006_sampled.problem.json` | `assert_pfe006_sampled.sh` | **S3**, s2.3 | earned the S3 retirement at SF3 (with `pfe006-escalate`) |
| `pfe006-escalate` | `Pf_e006_escalate.problem.json` | `assert_pfe006_escalate.sh` | **S3**, s2.3 | earned the S3 retirement at SF3 (with `pfe006-sampled`) |
| `pfe006-farm-cuopt` **[GATED]** | `Pf_e006_farm_cuopt.problem.json` | `assert_pfe006_farm_cuopt.sh` | s2.10 (SF4) | retires NOTHING; records the farm on a real device |
| `pfe006-debt-cuopt` **[GATED]** | `Pf_e006_debt_cuopt.problem.json` | `assert_pfe006_debt_cuopt.sh` | s2.10 (SF4) | retires NOTHING; the policy's first run on genuinely unproven claims |

Seven lanes, seven documents, seven assert scripts, and every one accounted for
by a ledger row. **NONE of the seven joins `--lane all`**, which still runs
exactly the inherited seven CPU engine lanes -- and that is what makes this
campaign's byte-stability matrix mean anything. The two gated twins additionally
require `PF_E2E_CUOPT=1` and print `SKIPPED (gated)` with exit 0 without it, the
convention both WE smoke lanes established.

### 4.2 The ratchet, FINAL

| Entry | Refusal | Code | Landed | Retired | By lane(s) | Commit |
|---|---|---|---|---|---|---|
| **S1** | `solver.speculation` on a semantically LEGAL binding | `solver.speculation_not_executed` | SF0 | **SF2** | `pfe006-farm` | `63d4897` |
| **S2** | `certification.policy.mode: terminal_only` | `solver.certification_mode_not_executed` | SF0 | **SF3** | `pfe006-debt` | `59b4985` |
| **S3** | `certification.policy.mode: sampled` | `solver.certification_mode_not_executed` | SF0 | **SF3** | `pfe006-sampled`, `pfe006-escalate` | `59b4985` |

**All three are RETIRED, each by a green lane and never by a code reading, and
each FLIPPED rather than deleted** in `pf_RefusalInventory_Engines_Tests.cpp` --
the refusal case became an acceptance case in the same file, with the old
refusal kept verbatim in the comment beside it. **SF4 retires nothing and
touches none of the three.**

### 4.3 The two semantic rules -- STANDING, and they never retire

| Rule | Code(s) | Status |
|---|---|---|
| A `speculation` block is legal ONLY at a `priceSubproblem`, and only under an engine whose capabilities include **lp** | `solver.speculation_role_incompatible`, `solver.speculation_lp_capability_required` | **STANDING** -- never retires |
| `certification.policy.sampleRate` lies in (0, 1], and is present **exactly when** `mode` is `sampled` | `schema.minimum` / `schema.maximum`, `solver.certification_sample_rate_required`, `solver.certification_sample_rate_not_applicable` | **STANDING** -- never retires |

These are document errors, not withheld capabilities, and both are pinned on
BOTH branches -- the refusing case and the accepted case -- because a rule
asserted only where it fires is satisfied by a predicate hard-wired to true.
They survived SF2 and SF3 unchanged and they survive this close unchanged.

The one acceptance and the one warning stand with them: `mode: always` is
ACCEPTED and is semantically identical to the block being absent
(`certificationAlwaysIsAccepted()` pins the identity in bytes), and
`solver.certification_seed_unused` warns rather than errors on a seed written
beside `always`.

### 4.4 The token registry, FINAL

**The wire vocabulary is TWO words.** `SUBPROB_SOLUTION.retCode.value` carries
`proven` or `unproven`, and nothing else ever.

| Token | Where | Meaning |
|---|---|---|
| `proven` | `SUBPROB_SOLUTION.retCode.value` | the child's own engine proved its own emptiness claim; the master does not ledger it |
| `unproven` | `SUBPROB_SOLUTION.retCode.value` | the child cannot prove its own claim; the master ledgers it as debt |

**The five master-side events**, all on the PF_LOG structured stderr stream and
not one byte of them on stdout:

| Event | Fires when |
|---|---|
| `terminal_skip` | a claim is deferred under `terminal_only` |
| `sampled_skip` | a claim is deferred because its draw was >= the sample rate |
| `certified_inline` | a claim is certified at the round it was made |
| `certified_at_terminal` | a deferred claim is settled by the candidate-terminal interception |
| `audit_fail` | a certification found an improving column where the claim said there was none |

**Why two and not seven.** SF2 reserved seven spellings and SF3 measured that
five of them are not statements the CHILD is in a position to make. A reply
carries what the child knows: whether its own engine proved its own claim -- the
one fact the master cannot compute for itself. It does not know whether the
claim was skipped, sampled, deferred, settled at a terminal round or audited,
because every one of those is a decision the MASTER makes. A child stamping
`certified_at_terminal` would be reporting a decision it did not make and could
not see. Nothing was dropped: two entries turned out to be wire tokens and five
turned out to be events, with their meanings intact.

**`pfCmd_ns::cmd_CERTIFY = 27`**, in `pf_Globals.h`'s Solve group -- the group
runs 20 (`SOLVE`) through 26 (`RESUME`) and no id in the file was 27. It rides
the existing commands copy at `pf_ReducedCosts_Listener.cpp:213-225`, which
already carries every command and every command option to the child, so the
rider is additive payload on a field that is already carried, decoded and
delivered. **`Messenger.idl` is byte-untouched across the whole campaign**: no
struct grew and no type support was regenerated.

### 4.5 What the wire and the state machines did NOT gain

* **No IDL change**, no struct growth, no type-support regeneration.
* **No new solver state and no new transition.** `tests/fixtures/pf_solver_state_transitions.csv` is unmoved at **76 rows** across all five passes -- a farmed exchange and a rider are ORDINARY reduced-costs cycles, which every lane proves by measuring **zero** `state.command_rejected` records of a machine holding a problem (outside `st_NONE`) on the services' streams.
* **No results-envelope field.** No `pf.results_envelope.v1` field carries a ledger, a draw or a settlement; every stamp is PF_LOG stderr.
* **No vendor file edited and no vendor patch extended.** `git diff --stat -- vendor_patches/` is empty across the campaign.

---

## 5. THE OPEN LEDGER -- handed on, post-campaign

Nine items. None is a defect this campaign introduced and left; each is a
sharpened question or a bounded piece of work that a later owner should decide
on.

1. **`PF_PRICING_FORCE_UNPROVEN` should take an ID-LIST.** Today the literal `1` means "every price child" and any other value is an exact service-id match. That is the smallest resolution SF3 could give a conflict between two parts of its brief, and it is ratified rather than elegant: a comma-separated id list would say what is meant without a magic value. Ratified follow-up of SF3 Deviation 2.
2. **Promote the `lp` capability fact and wire it to `caps()`.** The `speculation_lp_capability_required` rule consults a capability fact that is asserted rather than read from the adapter's own `caps()`. An engine whose LP support changed would not move the rule.
3. **Delete or wire `pf_DecompApp::DecompAuto`.** It is the only assigner of `m_Algo_ptr`, it still has no caller, and SF3 did not need it because `getDualForGenerateVars()` reaches the dual without it. Dead code in the file this campaign changed most.
4. **Align the child's `no_improving_column` stamp with `alpha`.** The master now adjudicates against `alpha` with DIP's own inequality; the child's stamp still compares against ZERO. That is a conservative over-approximation, which is the safe direction -- but the two ends now disagree DELIBERATELY where they used to be accidentally consistent and structurally wrong together. Documented rather than latent.
5. **Move the farm's admission gate from 0 to `alpha_b`.** The dual SF2 could not reach is captured, in the same function the gate lives in, so the obstacle is now a FREEZE rather than a missing number and the change is one identifier. SF3 Follow-up 3; not done here because R6 freezes the farm's behavior and `pfe006-farm`'s byte-stability is load-bearing evidence for this close.
6. **Rider-timeout handling.** See section 2.7. A rider that times out costs a full 600s deadline and leaves its claim unsettled; the behavior is safe and has never been exercised.
7. **A separate counter for audit-failed-yet-settled claims.** When a rider both settles a skipped claim and finds a column, the claim leaves the open ledger and `certified_at_terminal` increments alongside `audit_failures`. That keeps the D7 identities true and is what the escalate lane measures, but a future pass may prefer the two outcomes never be summed. SF3 Follow-up 7.
8. **A settle-the-whole-ledger mode for interior claims.** A claim skipped at an interior round is settled only if a later round happens to make it terminal. Correct under the terminal invariant -- only a terminal claim can cost the answer -- but a run where interior claims matter has no way to ask for them. SF3 Follow-up 5.
9. **Promptpack conformance rows for the two semantic codes.** **DEFERRED from SF4 by the pinning ruling** and recorded as a PLAN-SIDE item: it belongs to the promptpack's own conformance surface rather than to this campaign's tree.

---

## 6. HOW TO READ THE MARKS

Section 0 defines them; this section says why they exist.

**PROVEN-BY-HAND** claims can be checked without running anything: the fixture
README's sections 3, 4 and 5 carry the derivations, and every number in them
predates the machinery that produces it. **MEASURED (SFn)** claims are lane
output, recorded in `~/pf_run_reports/sf_passN_*.md`, reproducible by running
the lane the inventory table names. **RECORDED (SF4, GPU)** claims were measured
once each, on one device, by two gated lanes that assert theorems and tolerances
and compare no value against a CPU table -- so they are evidence about what
happened, and deliberately not oracles for what must happen next.

**The distinction is the campaign's discipline in one line:** an ORACLE that a
runtime disagrees with is a FINDING to stop on with both numbers, and an
assertion adjusted to fit a runtime is a fabrication. No ORACLE in this campaign
was adjusted, and where a first run came back red the cause was in that pass's
own new code every time.

---

## PFE-R addendum (2026-09-20)

*Appended by pass PFE-R. Nothing above this line is edited.*

**`R1` became 7 at `050c785`.** BH3-D set DIP's `InitVarsLimit=0` (the
column-provenance rule), so every campaign now opens in DIP's Phase I with NO
columns and spends one extra pricing round. Sections 1 and 4 above say
`R1 = 6`, PROVEN-BY-HAND (SF1); that proof was of a start that had DIP's init
columns `a1` and `b1` in it, and it was correct for that start. The seven-round
trace is derived by hand in `tests/fixtures/pfe006/README.md` section 4 (as
revised by this pass) and confirmed round by round by lane `pfe006-debt`.

**`z* = -61` and every settlement identity are unchanged.** The D7 identities,
`claims = 5`, the terminal invariant and the objective hold on every lane.

**Which asserts moved, and how.** The three lanes whose shift is a pure +1
translation -- `pfe006-debt`, `pfe006-k1`, `pfe006-rider-recover` -- were
re-baselined by pass DEBT-O (`debto_pfe006_oracle_20260920T091242Z.md`).
`pfe006-sampled` was RE-DERIVED by this pass, because the certification draw is
keyed on `(seed, child, round)` and different tuples are now drawn:
`certified_inline 3 -> 2`, `skipped 2 -> 3`, `residual 10058@4 ->
10058@4,10058@6`, riders `4 -> 3`, terminal override at A round 7. The two
farm-schedule pins of `pfe006-escalate` were re-derived by this pass too (the
paying farm is child B round 3, `distinct 3`; rounds 1, 2 and 4 are inert).

**`pfe006-farm` is NOT closed.** Its seven stamps, thresholds and 21 exchanges
were derived by hand and reproduced by the lane, but the hand trace has five
productive rounds and the lane measures six (DIP re-prices once at unchanged
duals after a cut-phase visit). Hand and run disagree, so by this campaign's own
rule (section 6: "an ORACLE that a runtime disagrees with is a FINDING to stop
on with both numbers") the assert was left untouched and the question is with
the owner (`pfer_oracles_*.md`, owner question 1). close1 (B34): closed since
PFE-R2 (2026-09-20) -- `assert_pfe006_farm.sh` pins five PRODUCTIVE rounds and
tolerates at most one repeat round at unchanged duals
(`tests/fixtures/pfe006/README.md` s11).

**`pfe006-escalate`'s audit coverage was lost at `3a333e6` (B1), not at
`050c785`.** B1's fast-fail retires the hook's manufactured empty reply as a
reported failure before it is adjudicated (TI-FD runs 1 and 2,
`tifd_design_20260920T094754Z.md` D3). The lane stays RED on its three audit
checks until pass TI-F changes the test hook; its farm pins are GREEN.

**One new dependency, stated because section 6 promises hand-checkability.**
Under the Phase-I start the round-1 request is the all-zero vector, so each
child's first column is its engine's choice among equally-priced points. HiGHS
returns the child's first model column (`a1`, `b1`), which is MEASURED, not
derived, and the hand trace is conditional on it (README section 4, round 1).

---

## TI-F ADDENDUM -- THE BEHAVIOR THAT HAD "NEVER BEEN EXERCISED"

This memo said of the unanswered-rider path that *"the behavior is safe and has
never been exercised"*. Both halves are now settled, and the first was wrong.

**EXERCISED.** Pass TI-D reproduced it (`pfe006-debt` + a stall on the terminal
rider, no `riderTimeout` block): the run converged and reported `status optimal /
proofStatus proved / serviceErrors [] / app exit 0` over a claim nothing had
proved. Pass TI-FD then measured the cost over a lie that withheld a column (run
7): `optimal / -59.75 / proved / gap 0.0` against a true optimum of `-61.0`.

**NOT SAFE, and the reason is precise.** The SETTLEMENT STAMP was safe -- it never
fired, exactly as this memo and `rider_timeouts.md` s11 argued. The RUN was not:
nothing in this system had ever connected "the stamp did not fire" to "the run must
not converge". Pass TI-F is that connection: a candidate-terminal round holding a
claim whose rider reply was never read ends the run with
`solver.terminal_claim_unsettled`, on any document and with no block to configure.
Lanes `pfe006-rider-unsettled`, `pfe006-rider-unsettled-false`,
`pfe006-inline-unsettled` and `pfe006-mixed-policy` measure it; see
`docs/design/rider_timeouts.md` s12.

**AND `pfe006-escalate` IS GREEN AGAIN.** This memo recorded the lane RED on its
three audit checks since B1, pending a test-hook change. TI-F made it: a
manufactured empty vector no longer raises the child's P2 failure notice, so the
lie reaches the master as a CLAIM instead of being retired as a reported failure
before anything adjudicates it. `audit_failures=2; escalated=1; residual=10058@1`,
objective `-61.0`, and the two PFE-R farm pins pass untouched.
