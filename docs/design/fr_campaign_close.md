# The Field Readiness campaign: CLOSE

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This is the closing record of the Field Readiness (FR) campaign. It is the
successor to [`sf_campaign_close.md`](sf_campaign_close.md), which is FINAL and
untouched. The ledger this campaign retired from is
[`fr_campaign_schema.md`](fr_campaign_schema.md); the design memos it built
against are [`rider_timeouts.md`](rider_timeouts.md) and
[`speculative_farming.md`](speculative_farming.md). None of them is edited here
-- this file cites them.

**EVERY CLAIM IN THIS MEMO CARRIES A MARK, and the marks mean exactly this:**

| Mark | Meaning |
|---|---|
| **PROVEN-BY-HAND** | derived on paper, before the machinery existed, and reproducible from the derivation alone |
| **MEASURED (FRn)** | read off a green lane in pass FRn and recorded in that pass's report |
| **RECORDED (FR5, GPU)** | measured in the close pass, on a real device, and asserted by nobody |

A claim with no mark is a statement about what this campaign DID, not about what
it found.

The mark discipline is inherited verbatim from `sf_campaign_close.md` s0 and s6,
and so is the rule behind it: **an ORACLE that a runtime disagrees with is a
FINDING to stop on with both numbers, and an assertion adjusted to fit a runtime
is a fabrication.** This campaign reached that stop twice, at FR3 and at FR4,
and honored it both times. Section 1 says so in those words.

---

## 1. CAMPAIGN SUMMARY

| Pass | Commit | Lands | Outcome |
|---|---|---|---|
| **FR0** | `481c0a5` | the timeout contract | GREEN; retires nothing, by design |
| **FR1** | `e9ddde9` | field hardening | GREEN; retires nothing |
| **FR2** | `7eb3359` | the settlement split | GREEN; retires nothing |
| **FR3** | *no commit* | rider timeouts | **AMBER** -- severed on a carriage blocker; replanned |
| **FR3a** | `0520852` | `riderTimeout` carriage; **retires T1** | GREEN |
| **FR3b** | `7af4519` | the detector, the response, the failure record | GREEN |
| **FR4** | *no commit* | the alpha gate | **AMBER** -- severed on a guard precondition; re-scoped |
| **FR4 (B2)** | `c70c14a` | the system-wide alpha gate | GREEN |
| **FR5** | *this pass, pending* | the campaign close | retires **nothing** |

**FR0 -- THE TIMEOUT CONTRACT (`481c0a5`).**
`guarantee.certification.riderTimeout` became spellable and validated, and every
executable form of it was refused by a ratchet entry naming what would retire
it. The pass changed **zero runtime behavior**, and the property that makes
that structural rather than empirical is a STRICTER case of SF0's no-carriage
rule: FR0 landed the block in the schema and in the validator and nowhere else,
and unlike SF0 it had **no accepted form at all** -- every well-formed,
well-paired `riderTimeout` reached the ratchet and was refused, and a refused
document never reaches canonicalization. Two ratchet entries (**T1** `fail_run`,
**T2** `degrade`) and two never-retiring semantic rules landed, together with
the FAIL-LOUD RULE, which is not a code and refuses nothing today but binds
every future value of `onExhaustion`: *no option may treat a timeout as a
certification; silence is not proof.* FR0 also established THE FR ANCHOR TABLE
-- the first 31-invocation measurement under the NINE-rule standing basis, the
ninth rule being the `gaps [...]` normalization that absorbed the wobble which
had moved W5 at SF4.

**FR1 -- FIELD HARDENING (`e9ddde9`).** Four changes, none of them a new
capability: the fail-safe default documented; `PF_PRICING_FORCE_UNPROVEN` given
an ID-LIST form, discharging the first item of the SF open ledger; the dead
`pf_DecompApp::DecompAuto` member and `m_Algo_ptr` deleted, discharging the
third; and cold-clone portability proved by configuring, building and running a
clone from the preset. The id-list change is the one with a proof obligation
attached, and it was met by SHA EQUALITY rather than by argument: the three
retired-hook lanes, running under the NEW invocation, settle at `sf_pass3`'s
recorded shas byte for byte.

**FR2 -- THE SETTLEMENT SPLIT (`7eb3359`).** The certification ledger's single
`certified_inline` total was quietly summing two different outcomes: claims
certified cleanly, and claims that settled only because an escalation audited
them. FR2 split the term, added `audit_settled` as a separate addend, and
restated the D7 identities so a reader can see both. The pass DERIVED its oracle
before it wired anything -- `audit_settled = 4` on `pfe006-escalate`, from
`sf_pass3` s6.2's event block -- and then measured 4.

**FR3 -- THE AMBER, NAMED HONESTLY (*no commit*).** FR3 stopped at TASK 1,
before any source edit, on a blocker found in its FIRST ACTION reads:
**`riderTimeout` had no carriage from the codec to the runtime**, and R13 granted
no file that could build one. FR0 had deliberately landed the block in the
schema and the validator and nowhere else, which was correct for a contract pass
and left FR3's brief resting on a link that did not exist. The pass put the
blocker to the plan as a STOP-AND-ASK, made **zero source edits**, left the tree
at HEAD bytes, and did not run the 31-lane baseline on the ground that a pass
with no edits cannot have moved it. The ruling returned was STOP at AMBER and
replan, which produced the FR3a/FR3b split. **This is the campaign's first
severance and it is a scope finding, not a health finding.**

**FR3a -- CARRIAGE AND THE T1 RETIREMENT (`0520852`).** The four-link carriage
FR3 found missing: the struct member, the parse and the canonical emission, the
node-attribute stamp, and the runtime read-back. On that foundation **T1 was
RETIRED** -- on the standing order, with the refusal first observed BLOCKING on
HEAD codec bytes and only then flipped, the old refusal kept verbatim beside the
new acceptance. Three fixtures landed. The pass named, in its NOT DONE section,
every piece of timeout BEHAVIOR it did not build, each assigned to FR3b.

**FR3b -- THE DETECTOR, THE RESPONSE, AND THE FAILURE RECORD (`7af4519`).** The
behavior: the deadline composed as `min(deadlineSeconds, replyTimeout)` and
rounded UP, because a deadline shortened by rounding would manufacture timeouts
the author never asked for; a retry loop that re-issues at a FRESH exchange
iteration, so each attempt is a genuinely new exchange the child's stale-price
guard cannot drop; and `fail_run`, which ends the run with the unsettled claim
NAMED. It landed the transport-neutral failure record, the evidence seam, the
`PF_PRICING_FORCE_RIDER_STALL` hook, and the three lanes T1's refusal had named
at FR0. The pass DEFERRED the liveliness lease with its risk recorded, and
recorded the campaign's most useful negative result in doing so -- s8.6, below.

**FR4 -- THE SECOND AMBER, AND THE B2 RE-SCOPE (*no commit*, then `c70c14a`).**
FR4's brief was to move the farm's admission gate from the conservative 0 to
`alpha_b`. The gate was built, compiled and RUN, and it did not engage on
`pfe006-farm`. The reason was not arithmetic -- SF2's derivation was VINDICATED
to six significant figures by that session's own measurement -- but a
**structural precondition the brief did not carry**: FR3's alpha capture was
guarded on the document carrying at least one certification policy, and
`Pf_e006_farm.problem.json` carries none. The measured schedule was therefore
the OLD three-stamp one, which is R11's schedule-disagreement stop, reached and
honored. The mirror-image finding was measured in the same pass: on
`pfe006-escalate`, which carries speculation AND a policy, the gate DID engage.
The single-line fix lay in a file R13 did not grant, so the pass severed with
nothing landed, and was re-scoped as **B2** -- widen the shared guard
(`policies.empty()` becomes `policies.empty() && farmSpecs.empty()`) so alpha is
captured once and consumed coherently system-wide. That is what `c70c14a` lands:
**one identifier AND one guard**, which is itself a correction to SF open-ledger
entry 5's estimate of "one identifier".

**FR5 -- THE CLOSE (*this pass*).** Retires nothing; the ratchet's story was
already told at FR3a. It runs the full closing matrix -- the 31 CPU invocations
plus the gated GPU pair and both cuOpt twins -- lands this memo, stamps the
ledger FINAL, lands the user-facing documentation, and proves by the matrix that
none of it moved an inherited byte. It edits **no source file** -- no `.cpp`, no
`.h`, no `.idl`, no schema, no CMake -- and it relinks nothing.

**THE TWO SEVERANCES, TOGETHER.** Both AMBERs were caused by the same class of
thing: a brief that assumed a link which the tree did not have. Neither was
caused by a wrong number, and in both cases the arithmetic the pass was sent to
land turned out to be right. What the campaign got for stopping was a correct
FR3a/FR3b split and a correct B2 re-scope; what it would have got for proceeding
is a half-executed carriage and a gate wired past its own precondition. **A pass
that severs cleanly with the tree at HEAD bytes is a campaign working, not a
campaign failing**, and both are recorded here as passes rather than hidden
inside the ones that succeeded them.

**THE TAG CEREMONY.** The campaign closes under the tag **`fr-complete-v1`**, to
be applied by the human ceremony on the merged base, exactly as `sf-complete-v1`
and `we-complete-v1` were applied before it. **No pass of this campaign applies
it**, and this memo does not assume it exists.

---

## 2. MEASUREMENTS

Every number below is cited to the pass report that recorded it, by name. None
is reconstructed from prose.

### 2.1 The timeout contract (FR0)

| Claim | Value | Mark |
|---|---|---|
| `riderTimeout` reaches the schema and the validator and nowhere else at FR0 | no struct member, no canonicalization, no emission | **structural**, `fr_campaign_schema.md` s2.2 |
| Ratchet entries added | **2** (T1 `fail_run`, T2 `degrade`), one shared code `solver.rider_timeout_not_executed` | **RECORDED (FR0)** |
| Never-retiring semantic rules added | **2** -- the pairing rule, the domain rule | **RECORDED (FR0)** |
| Runtime behavior changed | **zero** | **structural** -- no accepted form exists at FR0 |
| The FR anchor table | **31 invocations**, 30 equal to `sf_pass4` s10's C3, W5 different BY CONSTRUCTION | **MEASURED (FR0)** -- `fr_pass0_20260815T182947Z.md` s2 |
| W5's ninth-rule proof | 8-rule reading `5c175ea29aab0094` = `sf_pass4`'s A4 sha exactly; 9-rule reading `891aded4f60c48a0`, stable across the 1s jitter | **MEASURED (FR0)** -- s2.1 |

**T2 is the first entry in any of these ledgers with NO scheduled retiring pass,
and its message says so in those words.** That is recorded rather than smoothed
over, because a reader who has met only S1, S2 and S3 will expect every refusal
to name a pass.

### 2.2 The settlement split (FR2) -- the audit-settled accounting

**THE PER-LANE ORACLE TABLE**, derived in `fr_pass2_20260816T061732Z.md` s2.6
BEFORE the wiring, and measured after:

| Lane | claims | certified_inline | **audit_settled** | certified_clean | skipped | cert_at_term | audit_failures | escalated | residual_debt |
|---|---|---|---|---|---|---|---|---|---|
| `pfe006-debt` | 5 | 0 | **0** | 0 | 5 | 2 | 0 | 0 | 3 |
| `pfe006-sampled` | 5 | 3 | **0** | 3 | 2 | 1 | 0 | 0 | 1 |
| `pfe006-escalate` | 6 | 5 | **4** | 1 | 1 | 0 | 1 | 1 | 1 |

**MEASURED (FR2)**, every cell. The restated identities:

```
  D7 identity 1   claims == certified_clean + audit_settled + skipped
                  where certified_clean := certified_inline - audit_settled
  D7 identity 2   skipped >= certified_at_terminal                    (UNCHANGED)
  D7 identity 3   audit_settled <= certified_inline + certified_at_terminal,
                  AND audit_settled == 0 whenever audit_failures == 0
                                       or escalated == 0              (NEW)
  D7 identity 4   every terminal claim proven-or-certified            (UNCHANGED)
```

Identity 1 is algebraically the old one. **What it changes is what the ledger
PRINTS**: where the old line reported a single certified total that quietly
contained audit-tainted settles, the new line reports the clean total and the
tainted total as two addends a reader can see. `audit_settled = 4` on the
escalate lane is **DERIVED (FR2)** and **MEASURED (FR2)** -- derived 4, measured
4 -- and the lane itself only RECORDS it, because its trace is schedule-dependent
and asserting the literal would be the invented table its own header forbids.

### 2.3 The rider-timeout behavior (FR3a, FR3b)

**The deadline contract.** `min(deadlineSeconds, PF_SUBPROB_REPLY_TIMEOUT_SECONDS)`,
rounded UP to whole seconds. **MEASURED (FR3b)** at `wait_seconds=5` against
`reply_timeout_seconds=600` on two lanes and `15` against `600` on the third,
and asserted by all three. The reply timeout is a DEPLOYMENT-WIDE ceiling: a
document may ask to wait less than the deployment allows and may not ask to wait
more, because the ceiling is not the document's to raise.

**THE THREE-WAY FAIL-LOUD PROOF -- why a timeout CANNOT certify.**
`fr_pass3b_20260816T105445Z.md` s6.4, three independent structural reasons:

1. **NO ASSIGNMENT EXISTS ON THE PATH.** Every statement that settles a claim is
   downstream of both a `Filled` wait and a successful `getSubprobSolution`. The
   timeout path leaves the wait loop with `riderFilled == false` and reaches no
   such statement. **The action space at an expiry has exactly two members,
   RETRY and END; CERTIFY is not one of them.**
2. **THE SETTLEMENT STAMP CANNOT FIRE.** A timed-out claim is still `skipped`,
   so `everyClaimSettled` is false, so no `terminal_settle` is emitted and no
   round holding that claim can return empty to DIP.
3. **THE RESPONSE CANNOT REACH A CLAIM.** `failRunOnRiderTimeout()` has no
   access to `pfCertClaim` at all -- a function-local struct in another
   translation unit. *"The response half of the contract is not trusted to
   behave, it is simply not given the ability to misbehave."*

**AND IT IS MEASURED, NOT ONLY ARGUED (FR3b):** all three lanes assert that no
`terminal_settle` stamp exists and that no timed-out claim carries
`certified_at_terminal` or `certified_inline`.

**The three lanes, MEASURED (FR3b):**

| Lane | Checks | What it establishes |
|---|---|---|
| `pfe006-rider-fail` | **29** | 3 attempts numbered `0 1 2`, responses `retried retried fail_run`, 2 re-issues at distinct iterations `15 16`, app exit **9** (`exit_ServiceFailure`), envelope status error, code `solver.rider_timeout_exhausted`, `claim=unsettled`. **The control is half the lane:** child B is not named by the hook, answers inside the same 5s deadline and settles at the terminal |
| `pfe006-rider-recover` | **30** | 2 timeouts then recovery; **no** `response=fail_run`; child A `certified_at_terminal` PRESENT -- the debt SETTLED; exit 0, status optimal, objective `-61.0`, 6 rounds; **and the whole `pfe006-debt` ledger, value for value** |
| `pfe006-rider-departed` | **17** | theorem oracles asserted; `peerState` changed what the response DID -- 1 attempt of 5 instead of 5 of 5 -- and changed NOTHING about what the run concluded |

`pfe006-rider-recover` asserts the LEDGER and not just the retry count for a
stated reason: *a loop that re-issued nothing and merely waited `retries` times
would produce the same attempt count and settle nothing.*

**The failure record.** One PF_LOG line per expiry, on the timeout path only,
carrying every field of `rider_timeouts.md` s4's table plus four Tier-0 facts
beyond it. **Transport-neutral and asserted so (FR3b):** all three lanes grep the
record for `datawriter|datareader|dcps|opendds|inforepo|rtps|publication_matched|subscription_matched|liveliness`
and FAIL on a hit. `deadline_seconds` and `deadline_document` are both printed,
because after the `min` and the round-up they can differ. **"Not measured" is
never fabricated:** `last_reply_seen=0` and `last_reply_age_ms=-1` are what a
child that has never answered produces, because a zero age would read as "just
now".

### 2.4 THE SEAM AND ITS MEASURED LIMIT (FR3b s8.6)

The most useful thing this campaign learned about the evidence seam, and the
evidence that justifies the liveliness lease when someone builds it.

The stall hook's FIRST build ended a departing child with `_Exit` alone, on the
reasoning that closing a process's transport endpoints at once is the observable
event. **It is not. MEASURED (FR3b):** the master's peer count did not move for
the fifty seconds that followed, and the seam reported `process_alive` about a
child that was demonstrably gone.

```
child=10058 attempt=4 peer_state=process_alive evidence_source=endpoint_presence peers_present=2 peers_ever_present=2 response=fail_run
```

An endpoint match is a DISCOVERY fact; an abruptly dead process removes nothing
from discovery, and with no liveliness lease there is nothing to expire. With
the hook making the child LEAVE properly, the seam sees it:

```
child=10058 attempt=0 peer_state=departed evidence_source=endpoint_presence peers_present=0 peers_ever_present=2 response=fail_run
attempts spent: child 10058 = 1, child 10048 = 1 (budget 5 each)
```

**THE CONTRACT HELD ANYWAY, AND THAT IS THE POINT.** Under the wrong
observation the run still failed loudly, still named both claims, still
certified nothing; the only thing affected was how many attempts were spent --
which is the only thing `rider_timeouts.md` s5.1 permits `peerState` to affect.
This is exactly the failure mode s3 predicts, arriving from exactly the
direction s3 predicts, and **the detection/response separation is what contained
it.**

So the honest boundary is: **an ORDERLY departure is observable on the permitted
surface; an ABRUPT one is not, and a liveliness lease is exactly what would buy
it.** Both measurements are recorded because the first is the argument for the
second.

### 2.5 THE ALPHA GATE (FR4 B2)

**THE ORACLE** is `sf_pass2_20260815T100358Z.md` s4.5's `gate at alpha` column,
read from source rather than from any reproduction of it: **SIX stamps**, `1A`,
`1B`, `2A`, `2B`, `3B`, `4B`.

**Measured on `pfe006-farm` (CPU, `highs`) BEFORE any assertion was touched --
MEASURED (FR4):**

| | r1 A | r1 B | r2 A | r2 B | r3 A | r3 B | r4 A | r4 B | r5 |
|---|---|---|---|---|---|---|---|---|---|
| **SF2 s4.5 oracle** | farm (inert) | farm (inert) | FARMS | FARMS | no | farm (inert) | no | FARMS | none |
| **MEASURED** | farm, distinct 1 | farm, distinct 1 | FARMS, distinct 1 | FARMS, **distinct 2** | no | farm, distinct 1 | no | FARMS, distinct 1 | none |

**Every cell agrees.** And the thresholds the gate actually used, against the
oracle's alpha column -- **MEASURED (FR4)**, both children:

| stamp | block | measured `threshold` | SF2 s4.5 `alpha` | agree? |
|---|---|---|---|---|
| round 1, `10058` | A | `0.5` | 0.5 | **YES** |
| round 1, `10048` | B | `0.75` | 0.75 | **YES** |
| round 2, `10058` | A | `1` | 1 | **YES** |
| round 2, `10048` | B | `7` | 7 | **YES** |
| round 3, `10048` | B | `7` | 7 | **YES** |
| round 4, `10048` | B | `-0.333333` | -1/3 | **YES** (six figures) |

**This is the direct measurement of BOTH children the FR4 AMBER could not
obtain.** That AMBER's escalate corroboration covered block B's four cells only,
because child A never farmed on that lane; block A's `0.5` and `1` are
corroborated here for the first time, on the lane the oracle was derived for.

**THE CUOPT TWIN.** Run on an `NVIDIA GeForce RTX 5090` -- **MEASURED (FR4)**
and reproduced independently as **RECORDED (FR5, GPU)** in this close pass:

```
  10058 1 4 4 4 1 1 0 0 0        subproblem_id=10058; engine=cuopt; round=1; threshold=0.5
  10048 1 4 4 4 1 1 0 0 0        subproblem_id=10048; engine=cuopt; round=1; threshold=0.75
  10058 2 4 4 4 1 1 0 0 0        subproblem_id=10058; engine=cuopt; round=2; threshold=1
  10048 2 4 4 4 2 2 0 0 0        subproblem_id=10048; engine=cuopt; round=2; threshold=7
  10048 3 4 4 4 1 1 0 0 0        subproblem_id=10048; engine=cuopt; round=3; threshold=7
  10048 4 4 4 4 1 1 0 0 0        subproblem_id=10048; engine=cuopt; round=4; threshold=-0.333333
```

**Identical schedule, identical alphas, different LP engine.** That is a
substantive result and not a duplicate: **`alpha_b` is a dual of the MASTER's
restricted master problem, so it must not depend on which engine solves the
CHILD subproblems -- and it does not, to the digit.**

**THE INERT-FARM OVERHEAD, MEASURED (FR4).** Moving the gate from 0 to `alpha_b`
takes `pfe006-farm`'s farm stamps from **3 to 6** and its farmed exchanges from
**9 published / 9 answered to 18 published / 18 answered**. The three added
farms (`1A`, `1B`, `3B`) are **INERT** -- each admits exactly one column, the
`k = 1` column it already had:

```
-PASS  farm stamps: exactly 3 in the run (A and B at round 2; B alone at round 4)
+PASS  farm stamps: exactly 6 in the run (A and B at rounds 1 and 2; B alone at rounds 3 and 4)
-PASS  farmed exchanges: 9 published and 9 answered (3 farming blocks-rounds x 3 perturbed exchanges)
+PASS  farmed exchanges: 18 published and 18 answered (6 farming block-rounds x 3 perturbed exchanges)
```

So **9 of the 18 farmed exchanges buy nothing on this fixture.** That is the
honest price of matching DIP's own admission inequality, and it is recorded as a
measurement rather than defended: the objective, the round count, the counter
identities, the engine identity, the provenance and the state machines are
byte-identical across the change, and the check count is unchanged at 23. The
sharpened research question -- detecting inert farms dynamically and declining
them -- is FR open-ledger item 5.

**THE INERT-CONSUMER SAFETY ARGUMENT, proved twice.** Widening a SHARED guard
raises the question of what else consumes the capture. **Structurally:** both
cert-side consumers sit behind an empty `certK1` gate on a policy-free lane, so
neither can execute. **And MEASURED (FR4)**, on `pfe006-farm` and identically on
the twin:

```
  cert_claim 0   adjudicat 0   rider_publish 0   rider_reply 0
  proof_debt 0   settlement 0  escalat 0         certify 0
  Speculative farm round stamp     6
```

**The capture demonstrably FIRED** -- six stamps carrying real alphas prove it --
**and not one certification-side consumer executed.** The safety of widening a
shared guard does not rest on "the matrix stayed green"; the matrix is the
confirmation rather than the argument.

`pfe006-escalate` moved from **2 to 4** farm stamps under the same change, with
new farm assertions added -- the mirror-finding of the FR4 AMBER, now fixed and
asserted rather than merely observed. **MEASURED (FR4).**

### 2.6 Round counts and certification solves, as MEASURED

| Fixture / engine | K = 1 | K = 4 | Mark |
|---|---|---|---|
| `pfe006`, both children on **highs** | **6** rounds | **5** rounds | **MEASURED (SF2, SF3)**; unmoved across the whole FR campaign |
| `pfe006`, both children on **cuopt** | **6** rounds | **5** rounds | **RECORDED (FR5, GPU)** -- twins `pfe006-debt-cuopt` and `pfe006-farm-cuopt` |
| the same optimum in every row | `-61.0` | `-61.0` | **PROVEN-BY-HAND (SF1)**; **MEASURED** on every CPU lane; **RECORDED (FR5, GPU)** on both twins |

**Certification solves by policy, on `pfe006` -- unchanged by this campaign, and
that is the point.** `speculative_farming.md` s5.5's table stands: `always`
spends **5**, `terminal_only` spends **2**, `sampled` p=0.5 spends **4**, and
the guarantee is **identical** in all three rows. FR2 changed how the ledger
PRINTS its total and FR3b changed how long the master WAITS for a rider; neither
changed what any of them costs or concludes. **MEASURED (SF3)**, re-measured
green at every FR pass.

**RECORDED (FR5, GPU)** in this close pass, the `pfe006-debt-cuopt` ledger:

```
claims=5 certified_inline=0 skipped=5 certified_at_terminal=2
audit_failures=0 escalated=0 residual_debt=3
terminal round=6; residual named: 10058@3,10058@4,10058@5
```

Every cell equals `fr_pass2` s2.6's `pfe006-debt` oracle row, and the named
residual equals `fr_pass3b` s10.2's. **The policy's ledger on a real GPU is the
CPU ledger, claim for claim.**

---

## 3. THE FR OPEN LEDGER -- handed on, post-campaign

Nine items. None is a defect this campaign introduced and left; each is a
sharpened question or a bounded piece of work a later owner should decide on.

1. **The liveliness lease.** DEFERRED at FR3b with the risk recorded, and s2.4
   above is its measured justification: an ABRUPT departure is invisible on the
   permitted surface. It was not taken because `LIVELINESS` is a
   REQUESTED/OFFERED QoS -- **an incompatible pair does not degrade, it fails to
   MATCH** -- so a lease on the master's rider writer is a matched-QoS change
   reaching every child endpoint in the deployment, including endpoints built
   before it. That converts an observability improvement into a silently
   unpriced subproblem. **And the deferral costs nothing that matters:** a lease
   could only ever have improved the RESPONSE, never a conclusion. Fail-fast, if
   it is ever built, is still a timeout and never a certification.
2. **The mid-level rider lane.** Every rider lane in this campaign issues from
   the master to a leaf. A mid-level node that is both a child and a master has
   no lane exercising a rider across both of its faces.
3. **T2 / `degrade`.** Mid-run substitution on the failure-response machinery
   is the real work behind T2, and nothing in this build can do it. **T2 is
   REFUSED and handed to a future campaign with no pass scheduled** -- see s5.2.
4. **`inline_certify` as a claimKind.** FR3b's failure record carries it, because
   a rider can be issued against a claim the policy chose to certify inline, and
   `rider_timeouts.md` s4's list does not cover it -- s4 enumerates kinds of
   DEBT and that rider owes none. Named in the record rather than left blank;
   the contract's own table should catch up.
5. **Dynamic inert-farm detection.** The sharpened research question FR4 leaves:
   on `pfe006`, 9 of 18 farmed exchanges under the `alpha_b` gate are inert
   (s2.5). A gate that could tell in advance which farms will admit only their
   own `k = 1` column would recover that half. This is a *better* question than
   the one FR4 was sent to answer, and it exists only because the gate now
   matches DIP's inequality.
6. **The record-without-assert blindness sweep.** Several lanes RECORD
   schedule-dependent values they deliberately do not assert -- correct
   discipline, and it means a regression in a recorded-only value is invisible.
   A sweep should decide, per recorded value, whether a theorem-shaped assertion
   exists that would catch it.
7. **The RTPS/TAL migration.** The evidence seam is transport-neutral by
   contract and asserted so, but its one implementation reads endpoint presence.
   A migration is the test of whether the neutrality is real.
8. **A separate identity number for the gated twin's D7 identity 3.** FR2's new
   identity 3 occupies the next free number in the three CPU lanes; the gated
   `assert_pfe006_debt_cuopt.sh` already had an identity 3 of its own. The
   collision was recorded rather than resolved by editing a file that pass did
   not own.
9. **The Coverage campaign candidates.** Three, handed on as a group: a **Zimpl
   differential generator**, a **latency metamorphic suite**, and
   **error-surface enumeration**. Each is a coverage instrument rather than a
   feature, and each would have caught at least one thing this campaign found by
   hand.

**The SF open ledger's nine items are NOT restated here.** Three of them were
discharged by this campaign -- item 1 (the id-list) at FR1, item 3 (the dead
member) at FR1, and item 5 (the gate at `alpha_b`) at FR4 -- and
`sf_campaign_close.md` s5 remains their record. Item 5's own text estimated the
change at "one identifier"; as built it is **one identifier AND one guard**, and
that correction is recorded in `speculative_farming.md` s9.7 rather than in the
frozen SF memo.

---

## 4. RELATION TO THE LITERATURE

**The citation spine is reproduced from `sf_campaign_close.md` s3, unchanged,
because the mathematics did not move:**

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

**WHERE THE ALPHA GATE SITS AGAINST IT.** The FR campaign adds one item to that
picture and it is not a mathematical one either. Dantzig-Wolfe pricing admits a
column when its reduced cost beats the block's convexity dual -- DIP's own
admission inequality, evaluated K times per round once a farm exists. SF2 could
not reach `alpha_b` at the batch hook and recorded FINDING D5a with the vendor's
declaration quoted; SF3 reached it by overriding `getDualForGenerateVars()`, a
vendor virtual DIP already calls with the round's master dual vector; and FR4
moved the farm's own admission gate onto it, so **the farm now admits on the
same inequality the solver itself uses, rather than on a conservative
over-approximation of it.** The literature contribution is nil. The systems
contribution is that the number is *reachable at all* in a distributed
decomposition where the master holds the ledger and the blocks are separate
processes behind a wire, and it cost **no vendor edit**.

**AND THE CUOPT TWIN IS THE EVIDENCE THAT IT IS THE RIGHT NUMBER.** `alpha_b` is
a dual of the MASTER's restricted master problem. If the farm's gate were
accidentally reading something engine-local -- a child's basis, a solver
tolerance, an LP-implementation artifact -- then swapping the child engine would
move it. Swapping `highs` for `cuopt` on an RTX 5090 moves **nothing**: the same
six stamps, the same six thresholds to six significant figures, the same
schedule (s2.5). **That is a falsifiable prediction the campaign made and then
failed to falsify**, which is a stronger statement about the quantity's identity
than any amount of code reading, and it is the one place where having a GPU in
the loop bought a result that a second CPU could not have bought.

**What is new here remains systems work, not mathematics.** This campaign's
addition to that boundary is the part that runs when the boundary fails: a
deadline the document may lower but not raise, a retry that is a genuinely new
exchange rather than a repeated wait, an evidence seam that reports what was
OBSERVED rather than the call that observed it, a failure record that names the
unsettled claim, and a fail-loud invariant proved three independent ways and
measured on three lanes. **The closing measurement is of that boundary and not
of the mathematics:** a timeout contract was given to a policy whose riders had
never once failed to arrive, the riders were then starved on purpose, and the
run failed loudly with the claim named and nothing certified.

---

## 5. INVENTORY RECONCILIATION

### 5.1 Lane, document, assert script, ledger row -- NO ORPHANS

| Lane | Document | Assert script | Ledger row | Status |
|---|---|---|---|---|
| `pfe006-k1` | `Pf_e006.problem.json` | `assert_pfe006_k1.sh` | SF s2.7.1 (fixture, SF1) | the BASELINE; retires nothing |
| `pfe006-farm` | `Pf_e006_farm.problem.json` | `assert_pfe006_farm.sh` | SF **S1** | earned S1 at SF2; **re-pinned at FR4** to the six-stamp schedule |
| `pfe006-debt` | `Pf_e006_debt.problem.json` | `assert_pfe006_debt.sh` | SF **S2** | earned S2 at SF3; **re-pinned at FR2** for `audit_settled` |
| `pfe006-sampled` | `Pf_e006_sampled.problem.json` | `assert_pfe006_sampled.sh` | SF **S3** | earned S3 at SF3; **re-pinned at FR2** |
| `pfe006-escalate` | `Pf_e006_escalate.problem.json` | `assert_pfe006_escalate.sh` | SF **S3** | earned S3 at SF3; **re-pinned at FR2 and FR4** |
| `pfe006-rider-fail` | `Pf_e006_rider_fail.problem.json` | `assert_pfe006_rider_fail.sh` | FR **T1**, s2.3 | earned the T1 retirement at **FR3a**; behavior at FR3b |
| `pfe006-rider-recover` | `Pf_e006_rider_recover.problem.json` | `assert_pfe006_rider_recover.sh` | FR **T1**, s2.3 | earned the T1 retirement at **FR3a**; behavior at FR3b |
| `pfe006-rider-departed` | `Pf_e006_rider_departed.problem.json` | `assert_pfe006_rider_departed.sh` | FR **T1**, s2.3 | earned the T1 retirement at **FR3a**; behavior at FR3b |
| `pfe006-farm-cuopt` **[GATED]** | `Pf_e006_farm_cuopt.problem.json` | `assert_pfe006_farm_cuopt.sh` | SF s2.10 | retires NOTHING; the alpha gate on a real device |
| `pfe006-debt-cuopt` **[GATED]** | `Pf_e006_debt_cuopt.problem.json` | `assert_pfe006_debt_cuopt.sh` | SF s2.10 | retires NOTHING; **renumbered by inspection at FR3a** |

**Ten lanes, ten documents, ten assert scripts, every one accounted for by a
ledger row.** The two gated smoke lanes `cuopt-smoke` and `cuopt-roles-smoke`
carry no `pfe006` document and belong to the WE-era engine inventory; they are
run by this close and recorded in s5.4.

**NONE of the ten joins `--lane all`**, which still runs exactly the inherited
seven CPU engine lanes -- and that is what makes this campaign's byte-stability
matrix mean anything. The three FR rider lanes were added to `run_engines.sh` at
FR3b without joining `all`, which is why `E1` is byte-stable at
`361a9525f1509331`/108 across the whole campaign.

### 5.2 The FR ratchet, FINAL

| Entry | Refusal | Code | Landed | Retired | By lane(s) | Commit |
|---|---|---|---|---|---|---|
| **T1** | `certification.riderTimeout.onExhaustion: fail_run` | `solver.rider_timeout_not_executed` | FR0 | **FR3a** | `pfe006-rider-fail`, `pfe006-rider-recover`, `pfe006-rider-departed` | `0520852` |
| **T2** | `certification.riderTimeout.onExhaustion: degrade` | `solver.rider_timeout_not_executed` | FR0 | **NEVER** -- handed to a future campaign, no pass scheduled | none named | -- |

**T1 is RETIRED, by three green lanes and never by a code reading, and FLIPPED
rather than deleted** in `pf_RefusalInventory_Engines_Tests.cpp` -- the refusal
observed BLOCKING on HEAD codec bytes first, then the flip, with the old refusal
kept verbatim beside it. **T2 stands REFUSED**, and its message names what would
have to become true rather than inventing a date. **FR5 retires nothing and
touches neither.**

**The SF ratchet is untouched and FINAL where it stands:** S1 retired at SF2, S2
and S3 at SF3, recorded in `sf_campaign_schema.md` s2.3-s2.5 and s6. No FR pass
edited that file.

### 5.3 The FR semantic rules -- STANDING, and they never retire

| Rule | Code(s) | Status |
|---|---|---|
| A `riderTimeout` is legal ONLY beside a certification `policy` whose `mode` DEFERS (`terminal_only` or `sampled`) | `solver.rider_timeout_pairing` | **STANDING** -- never retires |
| `deadlineSeconds > 0`, `retries` a nonnegative INTEGER, `onExhaustion` one of `fail_run` / `degrade`; all three REQUIRED when the block is present | `solver.rider_timeout_domain`, `schema.required` | **STANDING** -- never retires |

Both are pinned on BOTH branches -- the refusing case and the accepted case --
because a rule asserted only where it fires is satisfied by a predicate
hard-wired to true. Both survived FR3a's retirement of T1 unchanged, which is
the property FR0 wrote them separately from the ratchet to guarantee.

**THE FAIL-LOUD RULE stands above both of them** and is not a code: *no option
of `onExhaustion` may treat a timeout as a certification.* At FR0 it refused
nothing and bound later passes; at FR3b it was **proved three independent ways
and measured on three lanes** (s2.3). It is now the campaign's strongest
structural claim and it never retires.

### 5.4 The closing matrix, and what did NOT move

**The 31 CPU invocations, byte-stable A4 to C3 at their FR anchors** -- the
`pfe006-farm` and `pfe006-escalate` rows at their FR4 shas
(`e1417cf3806331d8`/25 and `3c59532ef488a8d6`/22), every other row at its
established value. **MEASURED (FR5)**; the run detail is in
`~/pf_run_reports/fr_pass5_*.md`.

**The gated set, RECORDED (FR5, GPU)** under the `sf_pass0` s2.6 environment
applied per invocation and never exported:

| Lane | Verdict |
|---|---|
| `cuopt-smoke` | `16 passed, 0 failed` -- sha `0d0f6ab2019680dc`, **identical to `sf_pass0` s2.6** |
| `cuopt-roles-smoke` | `13 check(s)` -- sha `3f8342754efa5e7e`, **identical to `sf_pass0` s2.6** |
| `pfe006-farm-cuopt` | `21 check(s)`; 6 farm stamps, 18/18 farmed exchanges, 5 rounds, `-61.0` |
| `pfe006-debt-cuopt` | `24 check(s)`; the `pfe006-debt` ledger claim for claim, 6 rounds |

**What the wire and the state machines did NOT gain, across the whole FR
campaign:**

* **No IDL change.** `Messenger.idl` is byte-untouched across BOTH campaigns.
  `riderTimeout` reaches three **node attributes** on the MASTER module, which is
  existing carriage, not new wire.
* **No new solver state and no new transition.**
  `tests/fixtures/pf_solver_state_transitions.csv` is unmoved at **76 rows**
  across all of FR0..FR5. A rider retry is an ORDINARY reduced-costs cycle,
  which every lane proves by measuring **zero** `state.command_rejected` records
  of a machine holding a problem (outside `st_NONE`) on the services' streams.
* **No results-envelope field.** `pf.results_envelope.v1` gains nothing. The
  failure record is a PF_LOG stderr event; the envelope carries the RESPONSE's
  named error, which is a different thing.
* **No `pf_ErrorCodes` constant.** `solver.rider_timeout_exhausted` is a literal
  defined once as `pfRiderTimeoutErrorCode`, following the registry's own
  `category.event` grammar without widening a registry the pass did not own.
* **No vendor file edited and no vendor patch extended.**
  `git diff --stat -- vendor_patches/` is EMPTY across the campaign.
* **R5 intact.** No FR pass added a `std::cout` byte on a harness-parsed path.
  FR3b's only `std::cout` token is a `.flush()`, which emits no bytes of its own.

### 5.5 The token registry, FINAL

**The wire vocabulary is still TWO words**, exactly as `sf_campaign_close.md`
s4.4 left it: `SUBPROB_SOLUTION.retCode.value` carries `proven` or `unproven`
and nothing else, ever. **This campaign added NO wire token.**

What it added is **one `pricingDiag` phase token** and **one PF_LOG event**:

| Addition | Where | Pass |
|---|---|---|
| `rider_reissue` | `pricingDiag` phase | FR3b -- the only new phase token in the campaign |
| `event=rider_timeout` | master stderr, PF_LOG, timeout path only | FR3b |

`pfCmd_ns::cmd_CERTIFY = 27` is unchanged and unmoved; the rider retry re-issues
through the existing command carriage rather than adding one. **`pf_Globals.h`
is diff-EMPTY across the FR campaign.**

### 5.6 The ratchet's final states, in one place

| | |
|---|---|
| **T1** | **RETIRED at FR3a**, commit `0520852`, lanes `pfe006-rider-fail`, `pfe006-rider-recover`, `pfe006-rider-departed` |
| **T2** | **REFUSED, FINAL** -- handed to a future campaign, no pass scheduled, message says so in those words |
| **The two FR semantic rules** | **STANDING**, never retiring, pinned on both branches |
| **The FAIL-LOUD RULE** | **STANDING**, proved three ways at FR3b, binds every future `onExhaustion` value |
| **Every SF entry** | **UNCHANGED** -- S1 (SF2), S2 and S3 (SF3), both SF semantic rules standing |
| **Nothing retires at FR5** | recorded explicitly, so "retired nothing" and "forgot to say" cannot look the same |

---

## 6. HOW TO READ THE MARKS

Section 0 defines them; this section says why they exist, and it is
`sf_campaign_close.md` s6 applied one campaign further on.

**PROVEN-BY-HAND** claims can be checked without running anything. **MEASURED
(FRn)** claims are lane output, recorded in `~/pf_run_reports/fr_passN_*.md`,
reproducible by running the lane the inventory table names. **RECORDED (FR5,
GPU)** claims were measured on one device by gated lanes that assert theorems
and tolerances and compare no value against a CPU table -- so they are evidence
about what happened, and deliberately not oracles for what must happen next.

**The distinction is this campaign's discipline in one line:** an ORACLE that a
runtime disagrees with is a FINDING to stop on with both numbers. **This
campaign reached that stop twice and stopped both times** -- FR3 on a missing
carriage, FR4 on a guard precondition -- and in both cases the oracle turned out
to be right and the brief turned out to be incomplete. No ORACLE in this
campaign was adjusted. Where a first run came back red the cause was in that
pass's own new code every time, and where a first run came back red for a reason
that was NOT in the pass's own code, the pass severed rather than widen its
grant.
