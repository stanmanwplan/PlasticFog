# The Field Readiness campaign: schema ratchet ledger

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the ledger the Field Readiness (FR) campaign retires from. It is the
successor to [`sf_campaign_schema.md`](sf_campaign_schema.md), which is **FINAL
and untouched**: that memo is the closed record of the Speculative Farming
campaign, stamped FINAL at the SF4 close under the tag `sf-complete-v1`, and
nothing in this campaign edits it. Where a fact is inherited rather than new,
this file names the section of that memo it comes from and does not restate it.

Seeded by pass **FR0** (the contract) with the additions of its Tasks 1 through
5. Every later pass of this campaign appends here.

The shape and semantics of the block below are in
[`rider_timeouts.md`](rider_timeouts.md). This file is the **ledger**: what was
added, what is withheld, and by which pass it stops being withheld.

---

## 1. THE CAMPAIGN

| | |
|---|---|
| **Base** | `sf-complete-v1` -- the SF campaign-close tip, `SF4: SF campaign close` |
| **Branch line** | `fr/base`, from which each pass forks its own branch (`fr/f0-contract` is FR0's) |
| **Report stems** | `~/pf_run_reports/fr_pass0_*.md` .. `fr_pass5_*.md`, one per pass |
| **Ledger** | this file. `sf_campaign_schema.md` is closed; a later campaign opens its own |

### 1.1 The passes

| Pass | Stem | What it lands | State |
|---|---|---|---|
| **FR0** | `fr_pass0` | **THE CONTRACT.** `guarantee.certification.riderTimeout` becomes spellable and validated; every executable form is refused by a ratchet entry naming what would retire it; [`rider_timeouts.md`](rider_timeouts.md) and this ledger; THE FR ANCHOR TABLE, the first 31-invocation measurement under the NINE-rule standing basis. **ZERO runtime behavior** | **FINAL -- GREEN**, commit `481c0a5`; retired nothing, by design (s2.5) |
| **FR1** | `fr_pass1` | **FIELD HARDENING.** The fail-safe default documented; `PF_PRICING_FORCE_UNPROVEN` given an ID-LIST form (SF open-ledger item 1); the dead `pf_DecompApp::DecompAuto` member and `m_Algo_ptr` deleted (SF open-ledger item 3); cold-clone portability proved from the preset. The id-list change is discharged by SHA EQUALITY against `sf_pass3`'s recorded shas, not by argument | **FINAL -- GREEN**, commit `e9ddde9`; retired nothing |
| **FR2** | `fr_pass2` | **THE SETTLEMENT SPLIT.** `audit_settled` lands as a separate accounting term, so the certification ledger stops summing clean settles with audit-tainted ones; the D7 identities are restated (identity 1 gains the addend, identity 3 is NEW and ties `audit_settled` to `audit_failures`/`escalated`). The per-lane oracle table was DERIVED before the wiring and then measured | **FINAL -- GREEN**, commit `7eb3359`; retired nothing |
| **FR3** | `fr_pass3` | **NOTHING -- THE PASS SEVERED.** Its brief assumed a carriage from the codec to the runtime that `riderTimeout` did not have, FR0 having landed the block in the schema and the validator and nowhere else. Stopped at TASK 1 with **zero source edits** and the tree at HEAD bytes; the 31-lane baseline deliberately not run. Replanned as FR3a + FR3b | **FINAL -- AMBER**, *no commit*; a SCOPE finding, not a health finding |
| **FR3a** | `fr_pass3a` | **CARRIAGE, and it RETIRES ENTRY T1.** The four links FR3 found missing: the struct member, the parse and the canonical emission, the node-attribute stamp, the runtime read-back. T1 retired on the standing order -- the refusal observed BLOCKING on HEAD codec bytes FIRST, then flipped, the old refusal kept verbatim beside the new acceptance. Three fixtures land | **FINAL -- GREEN**, commit `0520852`; **retires T1** |
| **FR3b** | `fr_pass3b` | **THE DETECTOR, THE RESPONSE, AND THE FAILURE RECORD.** The deadline as `min(deadlineSeconds, replyTimeout)` rounded UP; a retry loop re-issuing at a FRESH exchange iteration; `fail_run` ending the run with the unsettled claim NAMED; the transport-neutral failure record; the evidence seam; the `PF_PRICING_FORCE_RIDER_STALL` hook; the three lanes T1's refusal named at FR0. The liveliness lease DEFERRED with its risk recorded and MEASURED (s8.6) | **FINAL -- GREEN**, commit `7af4519`; retired nothing further |
| **FR4** | `fr_pass4` | **NOTHING -- THE PASS SEVERED.** The alpha gate was built and RUN and did not engage on `pfe006-farm`: FR3's alpha capture was guarded on the document carrying a certification policy, and that document carries none. SF2's arithmetic was VINDICATED to six significant figures; the fix lay in a file R13 did not grant. Re-scoped as B2 | **FINAL -- AMBER**, *no commit*; R11's schedule-disagreement stop, reached and honored |
| **FR4 (B2)** | `fr_pass4b` | **THE SYSTEM-WIDE ALPHA GATE.** The shared dual-capture guard widened (`policies.empty()` becomes `policies.empty() && farmSpecs.empty()`) so alpha is captured once and consumed coherently system-wide, and the farm gate moved from the conservative `0` to `alpha_b` -- **one identifier AND one guard**, which corrects SF open-ledger item 5's estimate. The SF2 s4.5 six-stamp schedule measured DIRECTLY on both children and reproduced on the cuOpt twin | **FINAL -- GREEN**, commit `c70c14a`; retired nothing |
| **FR5** | `fr_pass5` | **THE CAMPAIGN CLOSE.** The full closing matrix (31 CPU invocations plus the gated GPU pair and both cuOpt twins); [`fr_campaign_close.md`](fr_campaign_close.md); this FINAL stamp; the user-facing speculative-farming documentation. **Changes NO source file** and relinks nothing | **FINAL -- GREEN**; retires **nothing** (s2.7) |

**The three FR3 lanes do not exist yet and FR0 does not create them.** Naming a
lane in a refusal message before the lane exists is the standing discipline,
inherited verbatim through `sf_campaign_schema.md` s1.1: the refusal states what
would have to be true for it to go away, and the fixture is built by the pass
that earns the retirement, never by the pass that promises it. `pfe006` DOES
exist, having been built at SF1; the three rider lanes on top of it do not.

### 1.2 The rule this ledger enforces

Inherited verbatim, through `sf_campaign_schema.md` s1.2, from the Workbench &
Engines and capability-expansion campaigns before it:

> A definition the runtime cannot execute must produce a refusal and be
> declined at submit, rather than be half-executed.

and its companion:

> A retirement is earned by a green lane, never by a code reading, and the test
> that pinned the refusal is FLIPPED rather than deleted, so the retirement is
> proved rather than merely no longer contradicted.

**This ledger only ADDS.** No pass of this campaign may delete or weaken an
entry here, or in `sf_campaign_schema.md`, or in `we_campaign_schema.md`, or in
`capability_expansion_schema.md`, or in any refusal-inventory test. A pass that
earns a retirement marks the entry retired and names the green lane that earned
it; the row stays.

---

## 2. PASS FR0 -- what it ADDS

FR0 is a contract pass. It changes **no runtime behavior**: it lands the schema
shape and the semantic rules pass FR3 needs, and refuses every capability behind
them. It adds **no CSV transition row** (the 76-row table in
`tests/fixtures/pf_solver_state_transitions.csv` is frozen and is unmoved at
76), **no results-envelope field**, **no option pair or node attribute on the
DDS wire**, **no struct member**, **no fixture** and **no lane**.

### 2.1 Schema additions (Task 1)

| Addition | Where | Optional? | Materialized by default? | Emitted into canonical JSON? |
|---|---|---|---|---|
| `riderTimeout` | `$defs/solverCertification` | yes | no | **no** -- see 2.2 |

`schemaVersion` stays `pf.problem_definition.v1`. The test is
`capability_expansion_schema.md` section 1's, applied unchanged and inherited
through `we_campaign_schema.md` s2.1 and `sf_campaign_schema.md` s2.1: every
addition is optional and no existing field changed meaning. The addition is
strictly **tighter, never looser** -- every document carrying a `riderTimeout`
was already refused before this pass, when the key did not exist and
`additionalProperties: false` rejected it. So no document's outcome changed.

### 2.2 THE NO-CARRIAGE RULE, restated because FR0 is a stricter case than SF0's

**FR0 lands the block in the SCHEMA and in the VALIDATOR, and nowhere else.** It
has no C++ struct member, it is not carried through canonicalization, and it is
not emitted into any canonical document.

SF0 (`sf_campaign_schema.md` s2.2) could offer an accepted form that carried
nothing, because `mode: always` is semantically identical to its block being
absent. **FR0 has no accepted form at all**: every well-formed, well-paired
`riderTimeout` reaches the ratchet and is REFUSED, and every ill-formed or
ill-paired one is refused by a semantic rule. A refused document never reaches
canonicalization, so there is nothing for canonicalization to carry.

That makes the zero-behavior claim structural rather than empirical. **An
accepting path here would be code no test could exercise**, which the ratified
convention forbids. Emission -- of canonical fields, of DDS option pairs, of
node attributes -- lands with the RETIRING pass, beside the machinery that reads
it.

### 2.3 The refusals FR0 adds -- THE RATCHET

Two entries. Both are NOTE-shaped in nature (a timeout contract is a valid thing
to ask for; this build simply does not execute one) and REFUSAL-shaped in
mechanism, because the note emitter lives in `pf_ProblemGraph_Builder.cpp`,
which this pass does not own -- the substitution `we_campaign_schema.md` s2.3
records for W0's seven and `sf_campaign_schema.md` s2.3 records for S1, S2 and
S3.

| Entry | Refusal | Code | Kind | Landed | Retires at | Lane(s) | Status | Pinned by |
|---|---|---|---|---|---|---|---|---|
| **T1** | `certification.riderTimeout.onExhaustion: fail_run` | `solver.rider_timeout_not_executed` | **ratchet** | **FR0** | **FR3** | `pfe006-rider-fail`, `pfe006-rider-recover`, `pfe006-rider-departed` | **RETIRED at FR3a -- lanes pfe006-rider-fail, pfe006-rider-recover, pfe006-rider-departed** | `pf_RefusalInventory_Engines_Tests.cpp` |
| **T2** | `certification.riderTimeout.onExhaustion: degrade` | `solver.rider_timeout_not_executed` | **ratchet** | **FR0** | a **FUTURE campaign** -- NO PASS SCHEDULED | none named | **withheld -- FINAL, refused and handed to a future campaign; no pass scheduled** | the same |

**T1 and T2 share one code and are two entries**, which is the S2/S3 precedent
applied unchanged -- itself the `run_spec.mode_not_executed` precedent, where W3,
W4 and W5 were three ledger entries behind one code, distinguished by the value
the message names and retired by different passes. The code answers "which rule
refused this"; the entry answers "which pass makes it stop". They are different
questions and the ledger is where the second one is answered.

**T2 IS THE FIRST ENTRY IN ANY OF THESE LEDGERS WITH NO SCHEDULED RETIRING
PASS, and its message says so in those words.** Recorded explicitly, because a
reader who has only met S1, S2 and S3 will expect every refusal to name a pass.
Naming one for T2 would have been a promise this ledger could not keep: mid-run
substitution on the failure-response machinery is a different piece of work from
executing a timeout, and nothing in this build can do it. The standing
discipline is that a refusal states what would have to be true for it to go
away -- not that it invents a date.

**Every message NAMES what would retire it**, so a reader who hits one learns
that it is deliberate, and either when it stops being so (T1: pass FR3 and its
three lanes) or honestly that no pass is scheduled (T2).

### 2.4 The semantic rules FR0 adds -- THESE NEVER RETIRE

Document errors rather than withheld capabilities. They are **not ratchet
entries**: they survive FR3 unchanged, and a test file that pinned only the
ratchet would lose them the moment its entries flip. Both are pinned on **both
branches** -- the refusing case and the accepted case -- because a rule asserted
only where it fires is satisfied by a predicate hard-wired to true.

| Rule | Code(s) | Kind | Landed | Retires | Never retires because |
|---|---|---|---|---|---|
| A `riderTimeout` is legal ONLY beside a certification `policy` whose `mode` DEFERS -- `terminal_only` or `sampled`. Refused beside `mode: always`, inside a certification block with no policy mode, and with no certification block around it at all | `solver.rider_timeout_pairing` | **semantic** (legality) | **FR0** | **never** | A `riderTimeout` is a deadline on the CERTIFY RIDER, and only a deferring policy issues one. Beside `always` -- which certifies every unproven claim inline and defers nothing -- it times an exchange that never happens. This is the `certification.sampleRate` pairing rule applied to the field with the same shape, and it is stated in every direction for the reason that pair is |
| `deadlineSeconds` is greater than 0, `retries` is a nonnegative INTEGER, and `onExhaustion` is one of `fail_run` or `degrade`. All three are REQUIRED when the block is present | `solver.rider_timeout_domain`, `schema.required` | **semantic** | **FR0** | **never** | A deadline of zero or less names no wait at all; a negative or fractional retry count names no number of attempts; a word outside the pair is a typo or an invention rather than a capability being withheld. All three fields are required with no defaults, on the grounds `certification.policy.mode` is required on: a timeout contract the author did not state is a cost the author did not choose |

### 2.4a THE FAIL-LOUD RULE -- a constraint on every future value

Not a code and not a row in the tables above, because it refuses nothing today.
It is recorded here because it BINDS LATER PASSES:

> **No option of `onExhaustion` may treat a timeout as a certification. Silence
> is not proof.**

It is stated in the schema, in the validator's `onExhaustion` domain message and
in `rider_timeouts.md` s3.1. It is a constraint on every value this enum will
ever carry, not a property of the two it carries now. Its ground is the TERMINAL
INVARIANT of `speculative_farming.md` s5.3: no run converges on an unproven,
uncertified claim, and no combination of policy values switches that off. A
value meaning "assume the claim held" would switch it off through the back door.

### 2.5 What FR0 RETIRES

**Nothing.** FR0 is a contract pass; it executes no capability and therefore
earns no retirement. Recorded explicitly because "a pass that retired nothing"
and "a pass that forgot to say what it retired" must not look the same in this
ledger -- the rule `we_campaign_schema.md` s2.5 states for W0 and
`sf_campaign_schema.md` s2.6 states again for SF0.

**Every entry the Speculative Farming campaign left in a terminal state stays
there**, and section 3 below is the cross-reference that says where those states
are recorded. FR0 touches no SF-era inventory entry, no WE-era entry, no
capability-expansion entry and no workbench entry.

### 2.6 What FR0 ACCEPTS

**Nothing new.** There is no accepted form of `riderTimeout` at FR0 -- see 2.2.
What FR0 preserves is every acceptance that already stood, and this is asserted
rather than assumed: a certification policy with NO `riderTimeout`, in all three
modes, draws no new error and no new warning, does not materialize the member,
and canonicalizes to a fixed point. That is the ACCEPTANCE-UNCHANGED case in
`pf_RefusalInventory_Engines_Tests.cpp` and the ABSENT-BLOCK FIXED POINT in
`pf_ProblemInput_Tests.cpp`.

---

### 2.7 WHAT FR5 ADDS -- and the FINAL stamp

**FR5 adds NO schema field, NO refusal, NO semantic rule, NO lane, NO fixture
and NO runtime behavior.** It changes no source file -- no `.cpp`, no `.h`, no
`.idl`, no `schema.json`, no CMake -- and it relinks nothing. What it adds to
this ledger is the terminal state of everything above it, plus one document:
[`fr_campaign_close.md`](fr_campaign_close.md), the campaign close memo, which
carries the measurements and the open ledger and is cited rather than restated
here.

#### 2.7.1 What FR5 RETIRES

**Nothing.** Recorded explicitly, on the rule s2.5 states for FR0 and
`we_campaign_schema.md` s2.5 states for W0: "a pass that retired nothing" and "a
pass that forgot to say what it retired" must not look the same in this ledger.

#### 2.7.2 A RECORDED GAP: passes FR1 through FR4 appended nothing here

**Found by FR5 and recorded rather than smoothed over.** Section 6's addendum
convention, rule 1, requires each pass to add a numbered subsection under
section 2. Between FR0's commit `481c0a5` and FR5, **this file was not touched
by any pass** -- `git log -- docs/design/fr_campaign_schema.md` returns exactly
one commit. FR1, FR2, FR3a, FR3b and FR4 recorded their design work in
[`rider_timeouts.md`](rider_timeouts.md) and
[`speculative_farming.md`](speculative_farming.md) instead, and their measured
results in `~/pf_run_reports/fr_pass1..fr_pass4b`.

**The consequence, stated plainly:** T1's status cell above read `withheld` from
FR0 until this pass, although T1 was retired at FR3a -- so for four passes this
ledger disagreed with the tree about the campaign's central retirement. Nothing
downstream depended on the stale cell (the retirement is pinned by the FLIPPED
cases in `pf_RefusalInventory_Engines_Tests.cpp`, which are the actual
evidence), but a ledger whose whole value is that it records what the campaign
PROMISED cannot be four passes behind what the campaign DID.

**FR5's repair, and its limits.** This pass corrects the two status cells by
rule 2 and fills section 1.1's pass table by rule 5 -- the one part later passes
MAY revise in place. It does **not** retroactively author 2.7-per-pass
subsections for FR1..FR4: writing five subsections in the voice of passes that
did not write them would manufacture a record rather than repair one. The pass
table and [`fr_campaign_close.md`](fr_campaign_close.md) section 1 carry what
each pass landed, and each pass's own report carries its measurements.

**Handed on as a process item:** a campaign should verify its ledger append as
part of each pass's C6 audit, in the way each pass already verifies its
porcelain and its encoding gate. The FR campaign did not, and no gate caught it.

#### 2.7.3 THE RATCHET, FINAL

| Entry | Landed | Final state |
|---|---|---|
| **T1** | FR0 | **RETIRED at FR3a**, commit `0520852`, lanes `pfe006-rider-fail`, `pfe006-rider-recover`, `pfe006-rider-departed`. The refusal was observed BLOCKING on HEAD codec bytes first and then FLIPPED, the old assertions kept verbatim beside the new |
| **T2** | FR0 | **REFUSED -- FINAL.** Handed to a future campaign with **no pass scheduled**, and its message says so in those words. Mid-run substitution on the failure-response machinery is the work behind it, and nothing in this build can do it |
| **The two semantic rules (s2.4)** | FR0 | **STANDING**, never retiring, pinned on BOTH branches. They survived T1's retirement unchanged, which is the property s2.4 wrote them separately from the ratchet to guarantee |
| **THE FAIL-LOUD RULE (s2.4a)** | FR0 | **STANDING**, never retiring. At FR0 it refused nothing and bound later passes; at FR3b it was proved three independent ways and measured on three lanes |

**T1's `Retires at` cell in s2.3 still reads FR3 and is deliberately left
alone.** Rule 2 permits a retirement to change the STATUS CELL "and nothing
else", and FR3 is what FR0 honestly promised. That the retirement was earned by
FR3a rather than FR3 is the record of a pass that severed and was replanned, and
it belongs in the pass table and in the close memo -- not in a cell rewritten to
look as though the promise had been kept on the first attempt.

#### 2.7.4 THE SF RATCHET, still untouched

Every SF entry stands exactly where `sf_campaign_schema.md` left it, and **no FR
pass edited that file** -- section 3 below is the cross-reference, and it needed
no amendment. `certificationAlwaysIsAccepted()` and every other SF pin were
re-run byte-unmodified by every pass of this campaign, FR5's closing matrix
included.

#### 2.7.5 THE FINAL STAMP

**THIS LEDGER IS FINAL AS OF PASS FR5, 2026-08-16.** No later pass of the Field
Readiness campaign appends here; a later campaign opens its own ledger, as this
one opened its own from `sf_campaign_schema.md`.

**THE TAG.** The campaign closes under the tag **`fr-complete-v1`**, applied by
the **HUMAN CEREMONY** on the merged base, exactly as `sf-complete-v1`,
`we-complete-v1` and `capex-complete-v1` were applied before it.

> **`fr-complete-v1` is PENDING. FR5 does not tag, and no pass of this campaign
> applies it.** This ledger does not assume the tag exists.

The tag applies at **FR5**, whose commit carries the close memo, this stamp and
the user-facing documentation. Every mechanism the campaign built was landed and
committed by FR4 (`c70c14a`); FR5 changes no source and is the documentary
close.

---

## 3. THE SF RATCHET -- WHERE ITS FINAL STATES LIVE


| | |
|---|---|
| **Where** | [`sf_campaign_schema.md`](sf_campaign_schema.md) s2.3, s2.4, s2.5, and s6 |
| **State** | **FINAL as of pass SF4, 2026-08-15.** S1 RETIRED at SF2 (lane `pfe006-farm`); S2 RETIRED at SF3 (lane `pfe006-debt`); S3 RETIRED at SF3 (lanes `pfe006-sampled`, `pfe006-escalate`); both SF semantic rules STANDING and never retiring; s2.5's acceptance and warning standing |
| **This campaign's duty toward it** | **NONE, except not to break it.** Every SF pin stands and is re-run byte-unmodified by every pass of this campaign, `certificationAlwaysIsAccepted()` included. No FR pass may edit that file |

Recorded as a row here rather than restated, because a ledger that copied
another ledger's states would create two places for them to disagree. This is
the `sf_campaign_schema.md` s1 treatment of `we_campaign_schema.md`, applied
one campaign further on.

---

## 4. THE RETIREMENT SCHEDULE THIS CAMPAIGN IS WORKING TOWARD

| Entry | Retires at | What has to be green |
|---|---|---|
| **T1** | **FR3** | `pfe006-rider-fail` -- a rider that never returns, the deadline expiring, the retries spent, the run failing loudly with the claim NAMED; `pfe006-rider-recover` -- a rider returning on a LATER attempt, so the retry loop settles the debt rather than merely counting; `pfe006-rider-departed` -- a peer observed to leave, so `peerState` changes what the response DOES and not what the run CONCLUDES |
| **T2** | **unscheduled** | Mid-run substitution on the failure-response machinery. No pass is scheduled and this ledger does not schedule one |

**AMENDMENT, pass FR5, 2026-08-16 (addendum rule 4).** This section is now
HISTORY and the table above is left standing as FR0 wrote it. **T1's row was
discharged**, but by pass **FR3a** rather than by FR3: FR3 severed before any
source edit on a carriage blocker, and the replan split it into FR3a (carriage
and the retirement) and FR3b (the behavior). All three lanes FR0 named are
green and all three were built by the passes that earned the retirement, never
by the pass that promised it -- the standing discipline s1.1 states. **T2's row
is unchanged and is its final state:** still unscheduled, still refused, handed
to a future campaign. The current states are s2.7.3.

---

## 5. FREEZE

Unchanged at FR0, and each is a thing this pass measured rather than assumed:

* `tests/fixtures/pf_solver_state_transitions.csv` stays at **76 rows**.
* `pf.results_envelope.v1` gains no field.
* `Messenger.idl` is untouched; no DDS option pair and no node attribute is
  added.
* No fixture document is added or edited. The three stored policy documents are
  an ACCEPTANCE PIN: `pf_Catalog`'s round-trip suite green at an UNCHANGED check
  count is the measurement that FR0's codec change did not move an accepted
  document.
* No e2e lane is added, and no test hook is added or set.

**AMENDMENT, pass FR5, 2026-08-16 (addendum rule 4).** The list above is FR0's
freeze and it held for FR0. Across the campaign as a whole, **three of its five
bullets held to the end and two were deliberately spent by the passes that
earned T1's retirement**, which is recorded here so that a reader does not take
an FR0-scoped statement for a campaign-scoped one:

| FR0 freeze item | State at FR5 |
|---|---|
| the CSV stays at **76 rows** | **HELD** -- 76 data rows (77 lines with the header), diff EMPTY across `sf-complete-v1..HEAD`. A rider retry is an ORDINARY reduced-costs cycle, which every lane proves by measuring zero `state.command_rejected` records |
| `pf.results_envelope.v1` gains no field | **HELD** -- the failure record is a PF_LOG stderr event; the envelope carries the RESPONSE's named error, which is a different thing |
| `Messenger.idl` untouched; no DDS option pair, no node attribute | **PARTLY SPENT at FR3a.** `Messenger.idl` is byte-untouched across BOTH campaigns and no option pair was added -- but `riderTimeout` reaches **three node attributes** on the MASTER module, which is existing carriage rather than new wire, and is what LINK 3 of the four-link carriage means |
| no fixture document added or edited | **SPENT at FR3a** -- three fixtures, `Pf_e006_rider_fail`, `Pf_e006_rider_recover`, `Pf_e006_rider_departed`, built by the pass that earned the retirement |
| no e2e lane added, no test hook added or set | **SPENT at FR3b** -- three lanes and one hook, `PF_PRICING_FORCE_RIDER_STALL`. None of the three joins `--lane all`, which is why the inherited `E1` invocation is byte-stable across the whole campaign |

Also standing, and measured at every pass: `vendor_patches/` diff EMPTY,
`pf_Globals.h` diff EMPTY, no `pf_ErrorCodes` constant added, and no `std::cout`
byte added on any harness-parsed path.

---

## 6. THE ADDENDUM-ROWS CONVENTION


**Adopted BY REFERENCE from [`sf_campaign_schema.md`](sf_campaign_schema.md)
section 5, without change.** Its five rules govern this file exactly as they
governed that one, and they are not restated here for the reason rule 3 exists:
a convention copied into two places is a convention with two versions.

In summary, so that a later pass has no excuse to go and not read them:

1. a new pass adds a NUMBERED SUBSECTION under section 2, stemmed by its pass
   name -- `2.7 WHAT FR1 ADDS`, and so on -- rather than editing section 2's
   tables;
2. **a retirement is recorded by changing the STATUS CELL of the existing row
   and nothing else** -- `withheld` becomes `RETIRED at FR3 -- lanes
   pfe006-rider-fail, pfe006-rider-recover, pfe006-rider-departed`;
3. a row is never deleted, and neither is a section; a rule that turned out to
   be wrong is CORRECTED BY A NEW ROW that says so and cites the measurement;
4. a correction to an earlier pass's TEXT is an amendment paragraph beneath that
   text, marked with the pass making it and the date, leaving the original
   standing;
5. the campaign header (section 1) is the one part later passes MAY revise in
   place, and only to fill in a planned pass's contents once its brief exists.

**FLIP, DO NOT DELETE.** Inherited from the same section and from
`sf_campaign_schema.md` s1.2: the test that pinned a refusal is FLIPPED when the
refusal retires, with the old assertions kept verbatim in a comment above the
new ones, so the retirement is PROVED rather than merely no longer contradicted.
Pass SF3's treatment of `inventoryCertificationModes()` is the worked example
FR3 will follow for T1, and the two verbatim messages of `rider_timeouts.md`
s2.2 are the bytes its stash ceremony must first observe BLOCKING.

**Why append-only, in one sentence:** a ledger that can be rewritten records
what the campaign currently believes, and the whole value of this file is that
it records what the campaign PROMISED.
