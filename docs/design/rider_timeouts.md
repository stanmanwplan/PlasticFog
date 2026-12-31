# Rider timeouts: detection, response, and what silence is not

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The design memo for the TIMEOUT CONTRACT of the Field Readiness (FR) campaign.
It states what `guarantee.certification.riderTimeout` IS, what it deliberately
is NOT, the evidence a response is allowed to rest on, and the one rule none of
its options may ever break. **Nothing described here executes at pass FR0.**
This pass lands the CONTRACT -- one schema block, its two semantic rules, and
two ratchet refusals -- and every executable form named below is refused at
submit by an entry that names what would have to become true for the refusal to
go away.

The ledger is [`fr_campaign_schema.md`](fr_campaign_schema.md). The machinery
this memo governs is the CERTIFY RIDER of
[`speculative_farming.md`](speculative_farming.md) sections 4.1 and 5.3.1,
which this memo CITES and never edits: that document is the SF campaign's
record and the SF ledger is closed. The wire seam it reasons about is
[`engine_seam.md`](engine_seam.md).

---

## 1. WHAT THE BLOCK GOVERNS

A DEFERRING certification policy -- `terminal_only` or `sampled` -- does not
certify every unproven emptiness claim inline. It records the skip as PROOF
DEBT and settles that debt later by issuing a CERTIFY RIDER: an ordinary
reduced-costs exchange with `cmd_CERTIFY` appended to the commands the existing
builder already set, published to the child that made the claim, and waited on
(`speculative_farming.md` s5.3.1, "RIDER MECHANICS").

A rider that never comes back is therefore the one failure the whole proof-debt
mechanism depends on and does not yet name. Everything else in that design has
an answer: an audit failure escalates, an unproven claim at a candidate terminal
is intercepted, a refused document is declined at submit. A SILENT RIDER has no
answer at all.

**What happens today, and it is not this pass's to change.** The master waits
ONE full subproblem reply deadline --
`pf_DecompApp::subprobReplyTimeoutSeconds()`, the environment variable
`PF_SUBPROB_REPLY_TIMEOUT_SECONDS` with a default of **600 seconds**, clamped to
[1, 86400] -- and when nothing arrives, it leaves the claim unsettled. There is
no retry and no exhaustion response. **That is the ABSENT semantics of this
block**: a document with no `riderTimeout` behaves in every respect exactly as
it did before the block was spellable, and pass FR0 does not touch the wait.

---

## 2. THE CONTRACT (plan Rev 1.0 F1, verbatim)

`riderTimeout` is a sibling of `policy` inside `guarantee.certification`:

```json
"riderTimeout": {
  "deadlineSeconds": <number, > 0>,
  "retries":         <integer, >= 0>,
  "onExhaustion":    "fail_run" | "degrade"
}
```

**All three fields are REQUIRED when the block is present.** Nothing is
materialized. **An ABSENT block changes nothing anywhere** -- defaults-off; the
600s single-wait behavior above is the absent semantics and this pass does not
touch it.

### 2.1 The validation order, PINNED

The order is LEGALITY, then DOMAINS, then CAPABILITY -- the order this codec
already applies to `speculation` and to `certification`, and it is pinned
because a document that is illegal here is not a capability this build is
withholding, and reporting both at once would tell an author their document
will work in pass FR3 when it will not.

| # | Stage | Code | Kind | Retires |
|---|---|---|---|---|
| 1 | **PAIRING** | `solver.rider_timeout_pairing` | semantic | **never** |
| 2 | **DOMAINS** | `solver.rider_timeout_domain` | semantic | **never** |
| 3 | **THE RATCHET** | `solver.rider_timeout_not_executed` | ratchet, TWO entries | T1 at **FR3**; T2 in a **future campaign** |

**(1) PAIRING.** A `riderTimeout` is a deadline on an exchange only a DEFERRING
policy performs. It requires a sibling `policy` whose `mode` is `terminal_only`
or `sampled`. Three spellings are refused:

* beside `mode: always` -- `always` certifies every unproven claim inline and
  defers nothing, so it never waits on a rider;
* inside a certification block that states **no policy mode** -- there is
  nothing to pair with, and the rule is read BEFORE the policy is, so it still
  fires on the path where the policy read gives up;
* with **no certification block at all** -- a `riderTimeout` written one level
  too high, on `guarantee`. It draws `schema.unknown_property` as well and both
  reports are true, but the unknown-property report is conditional on
  `rejectUnknownProperties` and the pairing rule is not. That is the hole it
  closes: with unknown properties tolerated, a timeout contract written at the
  wrong level would have been dropped without a word.

**When pairing fires, THE RATCHET STAYS SILENT.** The validator returns, and the
unit suite asserts the silence rather than assuming it.

**(2) DOMAINS.** `deadlineSeconds <= 0` (no wait at all is a different request
rather than a fast one), `retries < 0` or a `retries` that is not an integer
(a fractional count names no number of attempts), and an `onExhaustion` outside
the pair are each an incomplete document rather than a withheld capability.
`retries` is read by hand rather than through `readUInt64()`, because that
helper reports a fractional or negative count as `schema.type` and this contract
names the domain code for both.

**(3) THE RATCHET**, reached only by a WELL-FORMED, WELL-PAIRED block. Both
entries travel through ONE code and are TWO ledger entries -- the S2/S3
precedent, itself the `run_spec.mode_not_executed` precedent: the code answers
*which rule refused this*, the ledger answers *which pass makes it stop*, and
those are different questions.

**BOTH CHILDREN OF A TWO-CHILD DOCUMENT DRAW THEIR OWN ERROR**, because the
rule runs per service binding. That is the S2/S3 shape as it was observed
blocking at SF3, and it is what pass FR3's stash ceremony will see.

### 2.2 The two refusal messages, VERBATIM

These are the bytes FR3's ceremony must observe blocking, so they are quoted
here and pinned whole -- not by a substring -- in
`tests/unit/pf_RefusalInventory_Engines_Tests.cpp`.

**T1**, `onExhaustion: fail_run`, at the block's pointer path:

> The current runtime does not execute a rider-timeout response: it waits one
> full subproblem reply deadline (PF_SUBPROB_REPLY_TIMEOUT_SECONDS, default 600
> seconds) and, when no reply arrives, leaves the claim unsettled -- it does not
> retry, and it takes no exhaustion response at all. The definition is valid and
> refused at submit. The refusal retires in pass FR3, lanes pfe006-rider-fail,
> pfe006-rider-recover and pfe006-rider-departed.

**T2**, `onExhaustion: degrade`, at the block's pointer path:

> The current runtime does not execute a rider-timeout response, and mid-run
> substitution on the failure-response machinery is not implemented: there is no
> way to swap what a run does on exhaustion once that run has started. The
> definition is valid and refused at submit. The refusal retires in a FUTURE
> campaign; NO PASS IS SCHEDULED to retire it.

T2 says so honestly. A message that named a pass which does not exist would be
a promise the ledger could not keep, and the standing discipline is that a
refusal states what would have to be true for it to go away -- not that it
invents a date.

---

## 3. DETECTION AND RESPONSE ARE DIFFERENT QUESTIONS

The single most important structural claim in this memo, and the reason the
block has three fields rather than one.

* **DETECTION** answers *has the evidence for this claim arrived?* It is a
  question about a deadline and a reply, it is decided master-side, and its
  answer is NORMATIVE: the deadline either expired or it did not.
* **RESPONSE** answers *what does this run do about it?* It is a policy choice,
  it is what `onExhaustion` selects, and it may consult evidence of varying
  quality -- including evidence that is best-effort and may be wrong.

Conflating them is the classic failure of distributed timeout handling: a system
that lets the QUALITY of its liveness evidence decide whether a deadline expired
will, sooner or later, decide that a peer which looks healthy must have answered.

**They are separated here so that no amount of uncertainty about the peer can
ever move the detection answer.** `deadlineSeconds` and `retries` belong to
detection and are exact. `onExhaustion` belongs to response and is the only
field a future implementation is allowed to make evidence-sensitive.

### 3.1 THE FAIL-LOUD RULE

> **No option of `onExhaustion` may treat a timeout as a certification. Silence
> is not proof.**

This is a NEVER-RETIRING rule of this contract, stated in the schema, in the
validator's `onExhaustion` domain message, and here. It is not a property of the
two options that happen to exist; it is a constraint on every option that will
ever exist.

The reason is the terminal invariant of `speculative_farming.md` s5.3: no run
converges on an unproven, uncertified claim, and that invariant is structural --
"no combination of policy values switches it off". A `onExhaustion` value that
said "assume the claim held" would switch it off through the back door, by
laundering an absence of evidence into evidence. A run that cannot settle a
claim must say so; it may FAIL, and a future campaign may let it DEGRADE to a
weaker but STATED guarantee, but it may not quietly pass.

`fail_run` is therefore the honest response and it is the one FR3 earns. It
fails the run with the unsettled claim **NAMED** -- the block, the round and the
child -- because a loud failure that does not say what went unproven is only
marginally better than a quiet one.

---

## 4. THE FAILURE RECORD

What a response is given to act on, and what it must record whether it acts or
not. The record is the interface between detection and response, and writing it
down at FR0 is what stops FR3 from inventing an ad-hoc one under time pressure.

| Field | Meaning | Source | Quality |
|---|---|---|---|
| `subprobServiceId` | the child that owed the reply | master state | exact |
| `blockIndex` | the block whose claim is unsettled | master state | exact |
| `roundIndex` | the pricing round the claim was made in | master state | exact |
| `claimKind` | why a rider was owed: `terminal_skip`, `sampled_skip` | the debt ledger | exact |
| `deadlineSeconds` | the deadline that expired | the document | exact |
| `attempt` | which attempt this was, 0-based; `attempt == retries` is the last | master state | exact |
| `elapsedMs` | how long the last attempt actually waited | master clock | exact |
| `peerState` | the neutral peer vocabulary of section 5 | the evidence seam | **BEST-EFFORT** |
| `evidenceSource` | which seam answered `peerState`, or `none` | the evidence seam | exact |
| `response` | what was done: `retried`, `fail_run`, `degrade` | the response | exact |

**Every field is exact except `peerState`, and the record says which one is
not.** A record whose fields are all presented alike invites a reader to trust
the weakest of them as much as the strongest. `evidenceSource` exists for the
same reason: a `peerState` with no stated provenance is an opinion.

The record is a PF_LOG event, as every stamp in `speculative_farming.md` s6 is.
**It is not a results-envelope field.** That memo's out-of-scope item 9 says no
`pf.results_envelope.v1` field carries a farm stamp or a debt ledger and that
campaign added none; making this record a results-document field is a contract
change that would earn its own pass.

---

## 5. THE NEUTRAL PEER VOCABULARY

Four values, and they are deliberately NEUTRAL -- they describe what was
OBSERVED, never what it means:

| Value | What was observed |
|---|---|
| `asserting` | the peer is currently asserting itself on the relevant topic |
| `process_alive` | the peer's process is up, with no assertion observed on the topic |
| `departed` | the peer was observed to leave |
| `unknown` | nothing was observed either way, including "the seam was not consulted" |

**`unknown` is a first-class value and not an error.** A vocabulary that forced
the seam to guess between the other three would manufacture certainty at exactly
the moment there is none, and the four-box table below is what that certainty
would corrupt.

### 5.1 THE FOUR-BOX CLASSIFICATION

For each observed peer state: what the timeout MEANS, and what a response is
allowed to conclude. **The middle column is the only one that varies. The right
column is identical in all four rows, and that is the point.**

| `peerState` | What the timeout most likely means | What the response may conclude about the CLAIM |
|---|---|---|
| `asserting` | the peer is alive and did not answer in time: overload, a lost reply, or a stuck solve | **NOTHING.** The claim is unsettled |
| `process_alive` | the peer is running but not participating: a wedged reader, a QoS mismatch, a partition split | **NOTHING.** The claim is unsettled |
| `departed` | the peer is gone: it will not answer this rider or any other | **NOTHING.** The claim is unsettled |
| `unknown` | no evidence either way | **NOTHING.** The claim is unsettled |

**The right column is the fail-loud rule, applied.** `peerState` may inform WHAT
A RESPONSE DOES -- a `departed` peer is a reason to stop retrying immediately
rather than burn the remaining attempts on a peer that cannot answer, and an
`asserting` peer is a reason to use them -- but it may never inform what the run
BELIEVES about the emptiness claim. No box in that table certifies anything.

This is why the vocabulary is neutral. `departed` does not mean "failed", it
means "observed to leave"; a peer that departed cleanly after answering every
other exchange is not a fault, and a vocabulary that called it one would push a
reader toward a conclusion the evidence does not support.

---

## 6. THE EVIDENCE SEAM

Where `peerState` may come from, and the contract that keeps it honest.

1. **The deadline is NORMATIVE. Aliveness is BEST-EFFORT.** Detection never
   consults the seam. If the seam is absent, wrong, or slow, the deadline answer
   is unchanged and `peerState` is `unknown` with `evidenceSource` `none`. A run
   with no evidence seam at all must behave exactly as a run with one that says
   `unknown`.

2. **STANDARD DCPS STATUSES AND QoS ONLY.** Liveliness, subscription and
   publication match statuses, and the QoS the topics already declare. That is
   the whole permitted surface.

3. **NEVER DISCOVERY-BACKEND-SPECIFIC.** No InfoRepo table, no RTPS discovery
   internals, no vendor participant registry, no side channel to a discovery
   process. The harness runs an InfoRepo today; that is a deployment choice and
   a contract that reached into it would silently stop being true the day a
   deployment used RTPS discovery instead -- and it would stop being true by
   returning a WRONG answer rather than `unknown`, which is the failure mode
   this clause exists to make impossible.

4. **The seam may only ever widen `unknown` into something more specific.** It
   is never permitted to contradict a deadline, to retract a recorded response,
   or to be consulted before the deadline has expired.

A response built on this seam is therefore correct-by-construction on a
deployment that provides no evidence at all: it retries what the document told
it to retry and takes the stated exhaustion response, having concluded nothing
about the claim.

---

## 7. WHAT RETIRES WHEN

| Entry | Refusal | Retires at | Earned by |
|---|---|---|---|
| **T1** | `onExhaustion: fail_run` | **FR3** | lanes `pfe006-rider-fail`, `pfe006-rider-recover`, `pfe006-rider-departed` |
| **T2** | `onExhaustion: degrade` | a **FUTURE campaign** -- no pass scheduled | not yet scheduled |
| **PAIRING** | `solver.rider_timeout_pairing` | **never** | -- |
| **DOMAINS** | `solver.rider_timeout_domain` | **never** | -- |

**The three FR3 lanes do not exist yet and FR0 does not create them.** Naming a
lane in a refusal message before the lane exists is the standing discipline of
this project: the refusal states what would have to be true for it to go away,
and the fixture is built by the pass that earns the retirement, never by the
pass that promises it. The three names describe the three things FR3 has to
show:

* `pfe006-rider-fail` -- a rider that never returns, the deadline expiring, the
  retries spent, and the run failing loudly with the claim NAMED;
* `pfe006-rider-recover` -- a rider that returns on a LATER attempt, proving the
  retry loop settles the debt rather than merely counting to `retries`;
* `pfe006-rider-departed` -- a peer observed to leave, proving that `peerState`
  changes what the response DOES and does not change what the run CONCLUDES.

**T2 is not scheduled and this memo does not schedule it.** Mid-run substitution
on the failure-response machinery is a different piece of work from executing a
timeout: it requires swapping what a run does on exhaustion after that run has
started, and nothing in this build can do that today.

---

## 8. WHAT IS DELIBERATELY ABSENT AT FR0, AND WHY

Stated here rather than left to be discovered, which is the SF3 emission
ruling's precedent.

1. **NO STRUCT.** There is no `pf_SolverRiderTimeout`, and
   `pf_SolverCertification` gains no member. Every well-formed, well-paired
   block is REFUSED by T1 or T2, so a struct member could only ever be populated
   by a document that never parses.

2. **NO CARRIAGE AND NO EMISSION.** The block is read in
   `validateSolverRiderTimeout()` and carried nowhere. It reaches no canonical
   document, no `contentHash`, no DDS option pair and no node attribute.

3. **NO RUNTIME READER, NO LANE, NO HOOK.** `pf_DecompApp` is not touched, the
   reply-wait discipline is unchanged, and no e2e lane is created.

**The reason all three are absent is ONE reason, and it is a ratified
convention rather than an aesthetic preference: shipping an unexercised
accepting path is forbidden.** Since every present block is refused at submit,
a carriage, an emission or a reader would be code that no test could reach --
a shape no test can hold to account. It lands with pass FR3, beside the
machinery that reads it, which is where `speculative_farming.md` s2.2 says
emission belongs and where SF2 and SF3 both put it.

**And the defaults-off claim is measured rather than asserted.** FR0 relinks
both service binaries through `pf_ProblemInput.cpp`, and the 31-invocation
matrix is byte-stable across that relink at 31 of 31. An absent block takes the
first return of the new function, and that is what the matrix says.

---

## 9. WHAT THIS MEMO DOES NOT COVER

* **The rider mechanics themselves.** `speculative_farming.md` s5.3.1 owns them
  and this memo cites it. That document is the SF campaign's record and is not
  edited here.
* **The reply-wait deadline as a general facility.**
  `PF_SUBPROB_REPLY_TIMEOUT_SECONDS` governs every subproblem exchange, not just
  riders. This contract does not change it, does not replace it, and does not
  propose that `deadlineSeconds` should override it -- how the two compose is
  FR3's to state, with a lane behind it.

  SEAM-1e (B74; seam1d Q1, option (a)) bounds the WAITS, not the ceiling: a
  master's wait for a child -- the price collect, the farm's wait, the rider
  ceiling `pfRiderWait()` takes and the resource collector (the serial loop was
  deleted by seams2) --
  takes min(`PF_SUBPROB_REPLY_TIMEOUT_SECONDS`, the campaign's remaining results
  window less a margin), floored at 1 s, where the window travels on every master
  module as `pf.results.waitSeconds` from what `pf_App` resolved, the margin is
  the larger of 5 s and a tenth of the window, and the campaign clock starts at a
  root's cmd_SOLVE, a resource master's `runBendersCampaign()` and a mid's first
  solve under the module's token (`pf_ReplyDeadline.h`). A master that knows no
  window keeps the environment deadline alone, and an explicit shorter deadline
  on a line still wins. `rider_policy_readback` keeps printing the configured
  ceiling in `reply_timeout_seconds`, because it reads back configuration (and
  three pfe006 ledgers carry it); `wait_seconds` beside it is the effective rider
  wait and stays 5/15 while the bound exceeds the rider deadline. The bound in
  force is stated on the master's own stream, `state.reply_deadline`,
  `phase=deadline; window_seconds=<w|none>; elapsed_ms=<n>; margin_seconds=<m>;
  environment_seconds=<e>; bound_seconds=<b>` -- outside `capture_lane.sh`'s
  ledger pattern.

  The window duration travels to every master; the hosts do not exchange or
  compare raw-clock epochs. Each master computes window minus its locally
  elapsed campaign time minus (pf.node_level + 1) x max(5 s, window/10).
  Its origin is the locally recorded arrival, or adoption without that mark;
  its own observed pause intervals are excluded, including relayed pauses.
  One extra margin at each level is a local reserve. It does not guarantee
  that a child finishes before its parent: delayed arrival, unequal holds or
  a shorter parent limit can reverse their deadline order. The parent's
  terminal uses the existing abandonment path. The record is written for
  EVERY wait, with `wait=<which>; remaining_ms=<n|-1>; exhausted=<0|1>` at the
  end. Per wait:

  | wait | site | bound before window1 | bound since window1 |
  |---|---|---|---|
  | readiness (T08) | `awaitChildrenReady()`, both paradigms | the readiness knob alone (then `PF_SUBPROB_READY_TIMEOUT_SECONDS`; since F-1 the key `pf.hosting.ready_timeout_s`, default 1,200 s) | min(that knob, remaining budget) |
  | price reply (T02/T03) | the batch collect, `pf_DecompApp` | min(env, window - margin - elapsed since the root's solve / the mid's first inner solve), floored at 1 s | min(env, remaining budget); exhausted -> no wait, ONE `WindowExhausted` terminal |
  | serial reply (T05) | the serial loop -- DELETED (seams2, S-1, D9) | as the price reply | (no such wait) |
  | farm (SF2) | the farm's k > 1 waits | as the price reply | as the price reply; exhausted -> 0 s (the farm is optional) |
  | resource response (T07) | `collectResourceResponses()` | as the price reply | as the price reply, with the resource twin of the terminal |
  | rider (T06) | `pfRiderWait()` | as the price reply | UNCHANGED in mechanism (waits1's, 19.B06): still floored at 1 s, never a terminal; its bound moves only because the clock now starts at adoption, stops in a pause, and a mid keeps two margins -- **since waits1 (19.B06): read PER ATTEMPT, no floor; see below** |

  An EXHAUSTED budget (less than one whole second left) is a terminal, not a
  1 s wait: the master records ONE `transport.window_exhausted` outcome (scope
  itself; always Abort; not recorded when an outcome of the round already
  aborts the campaign), publishes its failure envelope while the application
  still listens, and tells its owed children the campaign is over (`cmd_ABANDON`,
  docs/design/control_plane.md s1.2).

  **waits1 (19.B06; SY-005): THE BUDGET PER ATTEMPT.** Until waits1 the rider's
  wait was read ONCE per rider block and reused by every attempt, so
  (retries + 1) x the wait outlived the window: on a 60 s window with
  `deadlineSeconds 200, retries 2`, attempt 0 waited 53 s, attempt 1 was
  re-issued with 0.95 s of the budget left and waited another 53 s, and the
  application exited 3 at 60 s before `fail_run` fired. Now each attempt takes

      min(the rider ceiling, the remaining budget less the margin)

  computed WHEN THE ATTEMPT BEGINS -- the ceiling being min(`deadlineSeconds`
  rounded up, `PF_SUBPROB_REPLY_TIMEOUT_SECONDS`) as s11.2 composes it
  (`pfRiderWait()`), the budget the one above (`pf_RiderAttemptSeconds()`,
  `pf_ReplyDeadline.h`; `pfRiderAttemptWait()`, `pf_DecompApp.cpp`). A budget
  with LESS THAN ONE WHOLE SECOND left begins no attempt: the re-issue is not
  published (`phase=rider_reissue; ...; outcome=window_exhausted`, outside the
  ledger pattern) and the configured response follows at once -- `fail_run`
  names the claim (`solver.rider_timeout_exhausted`) while the application still
  listens, which then exits 9 on it. B74's 1 s floor is retired for the rider,
  the last wait that took it: no wait takes it now. The retries count keeps its
  meaning -- attempts, not seconds -- and a window the attempts fit inside
  (every registered rider lane: 5 s attempts under a 300 s window) is
  unchanged, byte for byte: `rider_policy_readback` prints attempt 0's wait,
  and the `rider_timeout` record prints each attempt's own.

  **waits1 (19.B06; B83): THE ORIGIN IS THE ARRIVAL.** The clock above started
  at ADOPTION; a root adopts a queued campaign's module only when the campaign
  before it ends, so a campaign that waited 52 s behind another was handed a
  fresh 54 s its application no longer had. A master's clock is now dated at
  the campaign's ARRIVAL -- the first `state.module_adopted` record of its
  submission that the master's readiness hook noted
  (`noteCampaignArrival()`; since admit3 a root also notes it itself when it
  tells a submission it waits, a resource leaf publishing nothing before the
  release) -- and the deadline record ends
  `origin=arrival|adoption; queued_ms=<n>`. A master with no remote child notes
  no arrival and starts at adoption; a root's rerun and a mid's re-adoption keep
  window1's rules. A budget spent while queued ends the campaign at once with
  ONE `transport.window_exhausted` (at the readiness wait if it is spent there).
* **Farm exchange timeouts.** A speculative farm's K exchanges also wait, and
  they are NOT riders: a farmed column that never arrives costs an opportunity,
  while a rider that never arrives costs a PROOF. The two deserve different
  answers and this contract deliberately names only the second.

---

## 10. AS BUILT -- the FR3a addendum

*Added by pass FR3a, 2026-08-16. Everything above this line is pass FR0's, as
FR0 wrote it, and none of it is edited: this section records what happened when
the block was finally given a way to reach the runtime.*

**The original FR3 was SPLIT.** Pass FR3 stopped at AMBER without a source edit
(`fr_pass3_20260816T075422Z.md`) on a finding this memo's own section 8 predicts
but does not draw the consequence of: `riderTimeout` had NO CARRIAGE, so
retiring T1 would have made the three fixtures accepted while their blocks were
silently ignored -- strictly worse than the refusal, which at least told the
author the truth. The plan split the work in two:

* **FR3a (this pass)** -- the CARRIAGE and the T1 retirement. No behavior.
* **FR3b** -- the detector, the retry loop, the `fail_run` response, the failure
  record of section 4, the evidence seam of section 6, and the three lanes.

### 10.1 SECTION 8 IS NOW HALF FALSE, AND THIS IS WHICH HALF

| # | FR0's absence | At FR3a |
|---|---|---|
| 1 | **NO STRUCT** | **BUILT** -- four members on `pf_SolverCertification` |
| 2 | **NO CARRIAGE AND NO EMISSION** | **BUILT** -- canonical JSON, contentHash, node attributes |
| 3 | **NO RUNTIME READER, NO LANE, NO HOOK** | **HALF BUILT** -- the reader only |

* **Item 1.** `hasRiderTimeout`, `riderDeadlineSeconds`, `riderRetries` and
  `riderOnExhaustion`: three value fields and one presence flag, which is the
  `hasSampleRate`/`sampleRate` shape beside them rather than a new one.
* **Item 2.** The block reaches the canonical document, its `contentHash` is a
  fixed point across a re-emit, and it is stamped as three node attributes on
  the MASTER module. FR0 also named a DDS option pair; there is still none, and
  the block travels as node ATTRIBUTES exactly as `certification.mode` does.
* **Item 3.** `pfCertPolicy` gains the three fields and `pfReadCertPolicies()`
  parses them back. **The reply-wait discipline is BYTE-UNCHANGED and NO e2e
  LANE EXISTS** -- both are FR3b's, and section 10.5 names every piece.

FR0's stated reason for all three -- *"shipping an unexercised accepting path is
forbidden"* -- is what NOW REQUIRES the first two, and it is the reason the
third is only half done. Once T1 retires, a `fail_run` block parses; a parsed
block that reached nothing would be the unexercised path, inverted.

### 10.2 THE FOUR-LINK CARRIAGE, as built

It widens the groove `certification.policy.mode` already travels rather than
inventing a mechanism -- same guard, same prefix, same emission condition.

| # | Link | Site |
|---|---|---|
| 1 | the struct member | `pf_ProblemInput.h`, `pf_SolverCertification` |
| 2 | the parse | `pf_ProblemInput.cpp`, `validateSolverRiderTimeout()` -> a staging object copied at the foot of `validateSolverCertification()` |
| 2b | the canonical emission | `pf_ProblemInput.cpp`, inside the existing `present && mode != "always"` guard |
| 3 | the node-attribute stamp | `pf_ProblemGraph_Builder.cpp`, the boundary loop, MASTER-side beside `mode`/`sampleRate`/`seed` |
| 4 | the read-back | `pf_DecompApp.cpp`, `pfReadCertPolicies()` -> `pfCertPolicy` |

**THE BYTE-STABILITY KEY, and it is a theorem rather than a measurement that
happened to come out right.** Section 2.1's PAIRING rule forbids a
`riderTimeout` beside `mode: always` and forbids one in a certification that
states no mode, so a document carrying the block ALWAYS has mode `terminal_only`
or `sampled` -- exactly the case in which the stamp at link 3 ALREADY fires. The
carriage therefore adds FIELDS TO AN EMISSION THAT ALREADY HAPPENS and can never
cause one. Measured against that: the 31-invocation inherited matrix is
byte-stable at 31 of 31 across a relink of both service binaries.

**And no existing document's `contentHash` moves**, for a reason that needs no
measurement either: before this pass every well-formed block was refused by T1
or T2 and every malformed one by a semantic rule, so NO ACCEPTED DOCUMENT HAS
EVER CARRIED THE BLOCK, and there is nothing whose canonical bytes link 2b can
change.

**THE CHILD RECEIVES NOTHING NEW.** The rider is issued and waited on by the
MASTER (`speculative_farming.md` s5.3.1), so all three fields go to the master
module, exactly as the rate and the seed do and for the same reason. The child's
own stamp is still `mode` and only `mode`.

### 10.3 THE RATCHET

| Entry | Refusal | State after FR3a |
|---|---|---|
| **T1** | `onExhaustion: fail_run` | **RETIRED AT FR3a** -- kept verbatim in comment at four sites |
| **T2** | `onExhaustion: degrade` | **STILL REFUSED**, message byte-unchanged |
| **PAIRING** | `solver.rider_timeout_pairing` | still fires, still never retires -- observed |
| **DOMAINS** | `solver.rider_timeout_domain` | still fires, still never retires -- observed |

**WHAT T1'S RETIREMENT DOES AND DOES NOT MEAN.** The message asserted two
things. *"The definition is valid and refused at submit"* is now false. *"it
waits one full subproblem reply deadline ... it does not retry, and it takes no
exhaustion response at all"* is **STILL TRUE**, and section 1's "what happens
today" paragraph therefore still describes this runtime exactly. FR3a retired
the SUBMIT-TIME refusal and nothing else.

### 10.4 THE THREE FIXTURES

Section 7 said "The three FR3 lanes do not exist yet and FR0 does not create
them", on the standing discipline that the fixture is built by the pass that
earns the retirement. FR3a earns the retirement and builds the fixtures; **FR3b
builds the lanes.**

| fixture | `deadlineSeconds` | `retries` | attempts | what FR3b must show with it |
|---|---|---|---|---|
| `Pf_e006_rider_fail.problem.json` | 5.0 | 2 | 3 | every attempt expires, retries spent, the run fails loudly with the claim NAMED |
| `Pf_e006_rider_recover.problem.json` | 15.0 | 3 | 4 | a reply on a LATER attempt settles the debt -- the loop settles rather than counts |
| `Pf_e006_rider_departed.problem.json` | 5.0 | 4 | 5 | a departed peer stops the retries EARLY, and changes NOTHING about what the run concludes |

The departed fixture's retry budget is GENEROUS on purpose: "stopped early" is
only measurable against a budget larger than the number of attempts spent.

Each is `Pf_e006_debt.problem.json` with exactly four counted changes -- id,
description, one metadata key, and the block on BOTH children -- and each is
`terminal_only`, so the pairing rule is satisfied and the stamp fires.
**Pass FR3a proves only that they are ACCEPTED and that their block ROUND-TRIPS**
(the catalog's ingest-export-re-ingest contentHash case, +39 checks). No lane
runs them.

### 10.5 WHAT FR3a DID NOT BUILD -- every item, named as FR3b's

Stated here rather than left to be discovered, which is section 8's own
precedent.

1. **NO DETECTOR.** `waitForBlock()` at the rider collect still receives the
   process-wide `replyTimeout`. The `min(deadlineSeconds, replyTimeout)`
   composition FR3 settled as expressible in one line at that call site is NOT
   written.
2. **NO RETRY LOOP.** `retries` is carried and read by nobody.
3. **NO `fail_run` RESPONSE.** On a non-`Filled` status the collect still emits
   `pricingDiag("rider_reply", ..., "timeout")` and `continue`s, leaving the
   claim unsettled.
4. **NO FAILURE RECORD.** Section 4's ten fields are written nowhere.
5. **NO EVIDENCE SEAM.** Section 5's vocabulary and section 6's contract have no
   implementation; there is no `peerState` and no `evidenceSource`.
6. **NO STALL HOOK.** `pf_SubprobService_Solver_Manager.cpp` is untouched, so
   nothing can yet make a rider fail to return on purpose.
7. **NO LANES.** `pfe006-rider-fail`, `pfe006-rider-recover` and
   `pfe006-rider-departed` do not exist in `tests/e2e/run_engines.sh`.

**The fail-loud rule of section 3.1 is untouched and untouchable**, and nothing
in this pass approaches it: FR3a moved values, and a value cannot certify
anything.

---

## 11. AS BUILT -- the FR3b addendum

*Added by pass FR3b, 2026-08-16. Everything above section 10 is pass FR0's and
section 10 is pass FR3a's; neither is edited. This section records what happened
when the carriage was finally given something to do.*

FR3a's section 10.5 listed SEVEN things it did not build and named each one
FR3b's. All seven are built. Nothing in sections 1 through 9 needed changing to
build them, which is the strongest thing this section can report about the FR0
contract: **the contract was written before the mechanism and the mechanism did
not have to argue with it.**

| # | FR3a's absence | At FR3b |
|---|---|---|
| 1 | **NO DETECTOR** | **BUILT** -- `min(deadlineSeconds, replyTimeout)` at the rider collect |
| 2 | **NO RETRY LOOP** | **BUILT** -- `retries` bounds a re-issue loop, each attempt a fresh exchange |
| 3 | **NO `fail_run` RESPONSE** | **BUILT** -- a named envelope error, a nonzero exit, the claim named |
| 4 | **NO FAILURE RECORD** | **BUILT** -- section 4's fields, on the timeout path only |
| 5 | **NO EVIDENCE SEAM** | **BUILT** -- `pf_RiderMonitor.h`, matched-status only; the lease DEFERRED |
| 6 | **NO STALL HOOK** | **BUILT** -- `PF_PRICING_FORCE_RIDER_STALL` |
| 7 | **NO LANES** | **BUILT** -- the three of section 7, on FR3a's three fixtures |

### 11.1 THE READ-BACK CHECKPOINT -- FR3a's one open leg, closed

FR3a stated plainly that `pfReadCertPolicies()` had never been EXECUTED against
a rider-carrying document and that FR3b should treat a disagreement as a
finding. It executed, and there is no disagreement:

| fixture | document says | the reader returned |
|---|---|---|
| `Pf_e006_rider_fail` | 5.0 / 2 / fail_run | `deadline_seconds=5; retries=2; on_exhaustion=fail_run` |
| `Pf_e006_rider_recover` | 15.0 / 3 / fail_run | `deadline_seconds=15; retries=3; on_exhaustion=fail_run` |
| `Pf_e006_rider_departed` | 5.0 / 4 / fail_run | `deadline_seconds=5; retries=4; on_exhaustion=fail_run` |

Read back on BOTH children of each document, and asserted by all three lanes
rather than merely printed. Three DIFFERENT deadline/retry pairs is the part
that matters: one pair would be satisfied by a reader returning a constant.

### 11.2 THE DEADLINE COMPOSITION, which section 9 left for FR3 to state

> `PF_SUBPROB_REPLY_TIMEOUT_SECONDS` governs every subproblem exchange, not just
> riders. This contract does not change it, does not replace it, and does not
> propose that `deadlineSeconds` should override it -- **how the two compose is
> FR3's to state, with a lane behind it.**

**They compose as `min`.** The reply timeout is a DEPLOYMENT-WIDE CEILING and a
document may ask to wait LESS than the deployment allows; it may not ask to wait
more, because the ceiling is not the document's to raise. Measured at
`wait_seconds=5` against `reply_timeout_seconds=600` on two of the lanes and at
15 against 600 on the third.

The wait lands on a whole number of seconds because `waitForBlock()` takes
`std::chrono::seconds`, and a fractional deadline **rounds UP**: a deadline
shortened by rounding would manufacture timeouts the author did not ask for, and
that is the one direction a detector must never err in.

### 11.3 THE FAIL-LOUD RULE, AND WHY IT IS STRUCTURAL RATHER THAN OBSERVED

Section 3.1 says no option of `onExhaustion` may treat a timeout as a
certification. The build does not TRY to obey that rule; it cannot express the
violation. Three independent reasons, in the order a reader can check them:

1. **NO ASSIGNMENT EXISTS ON THE PATH.** Every statement that settles a claim --
   `claim.certified = true`, `m_CertifiedAtTerminal++`, the erase from the open
   debt ledger -- is downstream of `waitForBlock(...) == Filled` **and** a
   successful `getSubprobSolution()`. The timeout path leaves the wait with
   neither, and the code it then reaches contains no such statement. The action
   space at an expiry has exactly two members, RETRY and END.
2. **THE SETTLEMENT STAMP CANNOT FIRE.** A timed-out claim is still `skipped`,
   so `everyClaimSettled` is false and the round cannot be a settled terminal.
   This is the candidate-terminal interception of `speculative_farming.md` s5.3
   doing its job, unmodified.
3. **THE RESPONSE CANNOT REACH A CLAIM.** `fail_run` is executed by
   `pf_RmpService_Solver_Manager::failRunOnRiderTimeout()`, which has no access
   to `pfCertClaim` at all -- it is a different translation unit and a different
   type. It can end a run; it has no way to settle one.

Measured as well as argued: all three lanes assert that no `terminal_settle`
stamp exists and that no timed-out claim carries `certified_at_terminal` or
`certified_inline`.

### 11.4 THE EVIDENCE SEAM AS BUILT, AND WHAT IT CANNOT DO

`pf_RiderMonitor.h` is header-only and is the only implementation of section 5's
vocabulary. It reads ONE thing -- the publication-match status of the writer the
rider already travels on -- and classifies:

| observed | `peerState` |
|---|---|
| nothing ever matched | `unknown` |
| every peer that was ever present is gone | `departed` |
| some but not all peers gone | `unknown` -- see the attribution limit below |
| no peer has left | `process_alive` |

**`asserting` IS NEVER PRODUCED BY THIS BUILD**, and saying so is more useful
than a fourth branch that guesses. It is the value a finite LIVELINESS lease
would produce, and section 11.6 records why the lease was deferred.

**THE ATTRIBUTION LIMIT.** The permitted surface of section 6.2 yields COUNTS,
not identities: the DCPS specification's subscription builtin data carries no
content-filter expression, and a filter expression is the only thing that
distinguishes this build's two children from one another. So a partial loss is
reported `unknown` rather than attributed. Closing that would mean putting the
service id in a reader's `USER_DATA` QoS -- a matched-QoS change on every child
endpoint, which section 6.2 does not permit this seam to make on its own.

**THE NO-SEAM EQUIVALENCE OF SECTION 6.1 IS A PROPERTY OF THE TYPE.** A
default-constructed `pf_RiderPeerObservation` is `{unknown, none}`, and that is
also what `observe()` returns for a null writer, for a failed status read, and
for a caller that never calls it. There is exactly ONE spelling of absence and
no path produces a second, so a build with no seam is indistinguishable from
this one reporting `unknown`. `pfe006-rider-departed` asserts the biconditional
-- `peer_state=unknown` **iff** `evidence_source=none` -- across every record in
the run, which holds there because no peer of that run leaves while another stays.
It is not a rule of the type: a successful read also classifies a peer `unknown`
when no peer ever matched, or when one left while another stayed and which one is
not observable (the classification table in `pf_RiderMonitor.h`), and that record
carries `evidence_source=endpoint_presence`. Only one direction is general:
`evidence_source=none` always reads `unknown`.

### 11.5 WHAT THE DEPARTED LANE MEASURED, INCLUDING THE FIRST ANSWER THAT WAS WRONG

Recorded because it is the most useful thing this pass learned about the seam.

The stall hook's first build ended a departing child with `_Exit` alone, on the
reasoning that closing a process's transport endpoints at once is the observable
event. **It is not.** The master's peer count did not move for the fifty seconds
that followed: an endpoint match is a DISCOVERY fact, an abruptly dead process
removes nothing from discovery, and with no liveliness lease there is nothing to
expire. The seam went on reporting `process_alive` about a peer that was gone --
which is exactly the failure mode section 3 warns about, arriving from the
direction section 3 predicts.

**The contract held anyway, and that is the point of separating detection from
response.** The run still failed loudly, still named the claim, still certified
nothing; only the number of attempts spent was affected, which is the only thing
section 5.1 permits `peerState` to affect.

The hook now makes the child LEAVE -- it deletes its participant and then ends
the process -- and the seam reports `departed` with zero peers present, the
retries stop after ONE attempt out of a budget of FIVE, and the run still fails
with both claims unsettled. So the honest boundary is:

* an **ORDERLY** departure is observable on the permitted surface;
* an **ABRUPT** one is not, and a liveliness lease is exactly what would buy it.

### 11.6 THE LEASE: DEFERRED, WITH THE RISK RECORDED

A finite `AUTOMATIC` LIVELINESS lease is the stretch this pass was told to take
only if it was cheap and provably invisible. It is neither.

`LIVELINESS` is a REQUESTED/OFFERED QoS: a writer's lease must be no longer than
every matched reader's requested lease, so a lease on the master's rider writer
is a matched-QoS change reaching every child endpoint in the deployment,
including endpoints built before it. An incompatible pair does not degrade -- it
fails to match at all, which converts an observability improvement into a
silently unpriced subproblem. Section 6.2 permits "the QoS the topics already
declare"; this would declare a new one.

**DEFERRED, matched-status only, and the reason is above rather than in a
changelog.** Note that a lease would only ever have improved the RESPONSE: it
would turn section 11.5's abrupt departure from `process_alive` into `departed`
and stop the retries sooner. It could not have changed a single conclusion,
because no box of the four-box table certifies anything.

**CORRECTED BY waits1 (19.B06; SY-015): A LEASE EXISTS, AND THIS IS WHAT IT
DOES.** The paragraphs above say a lease was deferred; the tree already had one
on both halves of the pricing pair, and this record said otherwise. The
priority writers offer `AUTOMATIC` liveliness with a 5 s lease -- the master's
`REDUCED_COSTS` writer (`App_Rmp_Service.cpp`, `dw_qos_priority`) and every
child's `SUBPROB_SOLUTION` writer (`App_Subprob_Service.cpp`) -- and the readers
request 15 s: the master's `SUBPROB_SOLUTION` reader, the leaf's `REDUCED_COSTS`
reader, and a mid's faces (`pf_RmpService_Solver_Manager.cpp`, `midReaderQos`).
What it does, measured at waits1 STEP 1:

* Every liveliness CHANGE on those readers -- a writer becoming alive as well as
  one lost -- is logged `transport.liveliness_lost` with the counts and their
  deltas (`alive_count=...; not_alive_count=...; alive_count_change=...;
  not_alive_count_change=...`) and nothing else happens. The record names NO
  child: `LivelinessChangedStatus` carries a publication handle, and nothing on
  the permitted surface maps it to a service id (s11.4's attribution limit).
* A child SIGKILLed BEFORE its writer was ever asserted alive at the master (the
  nested degrade lane kills C1 before the solve) produces no event at all: the
  mid's alive count never counted it (`s1_R2`, 100 s of streams).
* A child that leaves on SIGTERM after one reply (`pf002 --degrade sub1`)
  produces `alive_count_change=-1` 40 ms after the TERM; the root's wait for it
  still ran its whole 20 s bound to `transport.timeout` (`s1_C4a`).

So the lease DETECTS a loss (a lease expiry is 15 s, an orderly leave at once)
and nothing ACTS on it: a wait for a lost child runs to its bound. Ending that
wait at the loss (SY-015, waits1 W-3) needs the loss attributed to a child, which
the record cannot do within waits1's files; it is left open with the owner
(waits1 Q1).

### 11.7 WHAT DID NOT CHANGE, AND IS WORTH SAYING

* **The CSV is still 76 rows.** A rider re-issue is an ordinary reduced-costs
  cycle and a timeout is a counter plus a named envelope error, so no state and
  no event was added. All three lanes assert that no state machine refused a
  command: zero `state.command_rejected` records on the services' error streams,
  where a refusal is written, those of a machine in `st_NONE` counted too.
* **The IDL is untouched.** The failure record is a PF_LOG event exactly as
  section 4 requires, and the response travels on the existing
  `pf_ResultsServiceError` path.
* **The absent semantics of section 1 are byte-exact.** A document with no
  `riderTimeout` takes the same wait, the same single attempt and the same
  `pricingDiag("rider_reply", ..., "timeout")` FR3a left in place. The proof is
  the 31-invocation inherited matrix -- which includes `pfe006-debt`,
  `pfe006-sampled` and `pfe006-escalate`, three lanes that DO carry a
  certification policy and DO issue riders and carry no rider timeout -- byte-stable
  at 31 of 31 across a relink of both service binaries.
* **Ratchet entry T2 still refuses `degrade`**, message byte-unchanged, and no
  pass is scheduled. `fail_run` acting does not make mid-run substitution on the
  failure-response machinery any more implemented than it was.

### 11.8 THE THREE LANES

| lane | fixture | hook | what it earns |
|---|---|---|---|
| `pfe006-rider-fail` | 5.0 / 2 | `10058` | every attempt expires, the retries are spent, the run fails loudly with the claim NAMED; child B is the control and settles normally inside the same deadline |
| `pfe006-rider-recover` | 15.0 / 3 | `10058:2` | a reply on a LATER attempt SETTLES the debt -- and the entire `pfe006-debt` ledger reappears, value for value, after the recovery |
| `pfe006-rider-departed` | 5.0 / 4 | `10058:depart,10048:depart` | a peer observed to leave stops the retries EARLY and changes NOTHING about what the run concludes |

Section 7's three names, written into a refusal message by pass FR0 before any
of them existed, are now three lanes that run.

---

## 12. AS BUILT -- the TI-F addendum

Pass TI-F, branch `tf/ti-f`. APPEND-ONLY: nothing above this line is edited, and
one sentence above it is now too weak to be left unqualified.

### 12.1 THE SENTENCE THAT WAS TOO WEAK

s11 argued, in three independent parts, that no response to a rider timeout can
settle a claim, and closed with: *"A timed-out claim is still `skipped`, so
`everyClaimSettled` is false and the round cannot be a settled terminal."*

Every word of that is true, and it is a statement about **the settlement stamp**.
It is not a statement about **the run**. Pass TI-D measured the difference on
`Pf_e006_debt.problem.json` -- a document that carries a certification policy and
**no `riderTimeout` block**, so the ABSENT semantics apply: one reply deadline, no
record, no retry, no `onExhaustion` value to consult.

    PF_PRICING_FORCE_RIDER_STALL=10058, terminal round 7:
      phase=rider_reply; round=7; block=1; ... 10058 ...; outcome=timeout
      (no event=terminal_settle anywhere -- s11 was right)
      app_exit_code 0 ; status optimal ; proofStatus proved ; serviceErrors []

The stamp was correctly absent and the run converged and reported a **proved
optimum** anyway. Nothing in the envelope named the claim, the child or the round.

Pass TI-FD then measured what that costs when the silence covers a lie that
withheld a column (`PF_PRICING_FORCE_FALSE_EMPTY=10048:from=5:stale`, run 7):

    status optimal ; objectiveValue -59.75 ; bestBound -59.75 ; gap 0.0
    proofStatus proved ; degradedBlocks [] ; serviceErrors [] ; app exit 0

against a true optimum of **-61.0**. The master adjudicated the claim correctly,
intercepted it, asked the certifier -- and when the certifier never answered,
published a wrong answer as a proved optimum.

### 12.2 THE ARM

One `if` at the settlement site of `pf_DecompApp::solveRelaxedAll()`, after the
rider pass and before the stamp:

    candidateTerminal && !everyClaimSettled && !abortRequested()
        -> failRunOnUnsettledClaim(...)

`everyClaimSettled` is now `pf_JudgeTerminal()`'s answer over an explicit
per-claim `settled` flag, and `settled` is assigned at exactly the two places a
rider reply is READ -- the confirmed branch and the audit-failure branch. It used
to be read off `skipped`, which is a statement about the LEDGER: an inline
certification is never `skipped`, so a rider issued for one and never answered
left the round looking settled. That was TI-FD F4b, and the same run's stamp said
`certified_inline=5` with one of the five timed out at the same millisecond.

A claim left in that state is DEMOTED (`event=inline_unsettled`) to named residual
debt -- `m_CertifiedInline--`, `m_AuditSettled--` if this claim had incremented it,
`m_CertSkipped++`, and an entry in the open ledger. At a non-terminal round the run
then continues with the debt named, which is the standing every other interior skip
has. At a candidate terminal the arm ends it.

### 12.3 ABSENT BLOCK = ONE WAIT, THEN THE ARM. NO RETRIES.

The absent semantics are byte-exact in every statement they execute: one wait of
`replyTimeout`, `riderRetryBudget` 0, the record gated on `hasRiderTimeout`, the
same `pricingDiag("rider_reply", ..., "timeout")` and the same `continue`. What
changed is only what happens AFTER the round: the claim is recorded unsettled with
`cause=timeout`, and a candidate-terminal round holding it ends the run. Omitting
the block buys one wait and the floor; it never buys silence.

### 12.4 THE TWO CODES ARE NOT FOLDED

| code | means | reached on |
|---|---|---|
| `solver.rider_timeout_exhausted` | THE POLICY YOU WROTE FIRED -- `onExhaustion: fail_run` after `retries` re-issues | a document that carries a `riderTimeout` block, at ANY round |
| `solver.terminal_claim_unsettled` | THE INVARIANT FIRED -- a candidate-terminal round held a claim no reply was read for | any document, any cause, block or no block |

They were deliberately not folded. The first is a CONFIGURED RESPONSE and is
asserted by name by `assert_pfe006_rider_fail.sh` and
`assert_pfe006_rider_departed.sh`; the second is the STRUCTURAL FLOOR. Folding
them would change those two lanes' envelopes and erase the difference between "the
policy you wrote fired" and "the floor you cannot switch off did".

The arm is guarded on `!abortRequested()` for exactly that reason: when the
configured `fail_run` has already fired, it WINS, and `pfe006-rider-fail`'s
envelope still carries exactly one `serviceErrors` entry -- measured byte-identical
across TI-F.

### 12.5 THE CAUSE VOCABULARY

`waitForBlock()` answered the single word `TimedOut` for a deadline that expired,
for a child that reported a pause, and for a child that reported a solver failure,
so the app could not say WHICH silence it had observed. `pf_ReplyTable` now carries
a per-slot `pf_ReplyRetireCause` -- `None`, `Deadline`, `WriteFailed`, `Paused`,
`ReportedFailure` -- cleared by `arm()`, written ONCE, by the first transition that
retires the slot, and read back on the pricing thread after the wait has already
returned. The
six words the arm can name are `timeout`, `reported_failure`, `paused`,
`write_failed`, `build_failed` and `lost`; the first four come from the slot, the
last two from the two rider sites that fail before a slot is ever waited on.

`routeFailure()`'s idempotent `TimedOut -> Accepted` return does NOT overwrite the
cause: a deadline that had already expired is not relabeled a reported failure.
That is asserted directly, in `pf_ReplyTable_Tests.cpp`. The same holds for every
retirement: a slot that already carries a cause keeps it, so a pause that arrives
after the same request's reported failure does not relabel the failure a pause
(`pf_RetirementCauseIsWrittenOnce`). And a retirement made for ONE request names
its iteration (`pf_ReplyTable::retireRequest()`, `pf_ResponseTable::retireRound()`):
the hook that matched a pause against the outstanding iteration retires that
iteration or nothing, never the request the collector armed in between
(`pf_PauseRetiresItsOwnIterationOnly`).

### 12.6 THE LANES

| lane | fixture | hooks | what it earns |
|---|---|---|---|
| `pfe006-rider-unsettled` | `Pf_e006_debt` (no `riderTimeout`) | `RIDER_STALL=10058` | the SHAPE of the hole. Before TI-F: `optimal / proved / exit 0 / serviceErrors []`. After: `error / exit 9 / claim=10058@7; cause=timeout`, and child B settles at the same round |
| `pfe006-rider-unsettled-false` | same | `FALSE_EMPTY=10048:from=5:stale` + `RIDER_STALL=10048` | the COST of it. Before TI-F: `optimal -59.75 proved gap 0.0`. After: the wrong answer is never presented as an optimum |
| `pfe006-stale-caught` | same | the same lie, NO stall | the same lie CAUGHT: `audit_failures >= 1`, `escalated 1`, objective `-61.0`, exit 0. The honest half of the pair |
| `pfe006-inline-unsettled` | `Pf_e006_escalate` | escalate's own lie + `RIDER_STALL=10048` | the stamp that COUNTED a claim nobody answered (F4b) |
| `pfe006-mixed-policy` | `Pf_e006_mixed` (new) | `UNPROVEN=10058` | F4a: a non-policy block's non-improving point used to declare the terminal round non-terminal, so the interception never ran at all |

s7's three names became three lanes at FR3b. These five are the floor under the
documents those three could not reach: the ones that configured nothing.

### 12.7 A STOP AND AN UPDATE DURING THE RIDER WAIT (net4e, NE-2; B36 row 13)

Measured by `pf_e2e_fi_rider_stop` and `pf_e2e_fi_rider_update` on the T1
fixture with the stall hook on child A for every rider reply, the command sent
against the campaign's snapshot the moment the master's rider to child A is
out (80 ms and 62 ms after it). A STOP at the root (`pf.problem_command.v1`,
verb `stop`) is published with no acknowledgment and WAITS: the rider loop
runs its whole budget -- three deadlines, two re-issues -- and the campaign
ends by the document's own `fail_run` (`solver.rider_timeout_exhausted`,
status `error`, exit 9) 15 s after the rider went out; the root applies the
queued `cmd_HALT` after that envelope (`halt_to_idle`, present in no stop-free
run), publishes no halted envelope, and relays nothing to the leaves. A SPOT
UPDATE (`pf.problem_update.v1`, a merge patch on `/execution` alone,
interrupt `never`) is accepted while the wait runs -- committed at revision 2,
the republish set the root alone, `update.distributed` answered, its
application exit 0 in about 2.2 s -- and the root adopts revision 2 only at
the idle the campaign's end leaves, the leaves nothing; the campaign's end is
the rider timeout's, unchanged. Neither command shortens or lengthens the
rider wait. Whether a stop should end a rider wait at once -- the rider loop
reading a queued halt between attempts -- is the owner's question (net4e's
report); the lanes pin what the tree does. Since close1 (time1 Q1) the master also
records each command's ARRIVAL inside the wait: one INFO record
`solver.rider_command_arrived` (`command=<update|stop>; child; round; attempt;
since_rider_ms; monotonic_us`) per open rider wait, its first arrival, on the
master's stream only, `since_rider_ms` on its steady clock from the wait's
attempt-0 rider_publish, so the two lanes prove the order on one clock; what the
master does with the command is unchanged. It is not a third failure code of
s12.4.
