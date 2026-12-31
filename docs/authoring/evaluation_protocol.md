# The authoring evaluation protocol

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

**No test in this repository evaluates the [prompt pack](https://stanmanwplan.github.io/PlasticFog/glossary/#prompt-pack) against a model:** every
conformance check here checks ARTIFACTS, and no test calls a model. The route was
evaluated with Claude Fable 5 while it was built, on an earlier build; this
repository does not hold that evaluation's record. This page is
the operational form of the protocol by which the pack is evaluated against a
model, outside the tree. It is written for the human who runs it.

**THE REPOSITORY NEVER CALLS A MODEL, AND NEITHER DOES THIS PROTOCOL FROM INSIDE
IT.** `tests/promptpack/run_conformance.sh` greps `promptpack/` and
`tests/promptpack/` for the shapes a model call takes and fails if it finds one.
The models are run by a person, in whatever interface they like, outside the
tree. The raw envelopes are saved outside the tree. Only the SCORES come back
in, and they come back in a close memo, not a fixture.

---

## 1. WHAT IS BEING MEASURED

One question, and it is answerable:

> **Does a model, given the pack's exact bytes and one request, produce a
> definition that passes the [codec](https://stanmanwplan.github.io/PlasticFog/glossary/#codec), passes `--deep`, and AGREES with its own
> monolith when run?**

Three verdicts, each from a command:

| Verdict | The command | What it proves |
|---|---|---|
| **codec** | `build/pf_App --problem <doc> --source-root <dir> --dry-run` | schema, topology, coupling ownership, placement, run spec, engines by role, constraint markers |
| **deep** | the same with `--deep` | every staged compile unit compiles, and the authoring conventions the compiler cannot see hold |
| **agree** | `tests/e2e/run_document.sh --agree` | the decomposition solved the problem the candidate WROTE |

And one number that no command can produce: **the [hand oracle](https://stanmanwplan.github.io/PlasticFog/glossary/#hand-oracle)**. Where a
request's oracle is derivable by hand, the request file carries it, and a run
that agrees with its own monolith but not with the oracle is a candidate that
modeled the wrong problem. That is the most expensive failure available here
and it is the reason the requests carry oracles at all.

---

## 2. THE PROTOCOL, STEP BY STEP

Every command below runs from the repository root.

### 2.1 Build the pack, once per mode, and record its digest

    build/pf promptpack build --mode <mode> --out packs/<mode>.txt
    sha256sum packs/<mode>.txt >> packs/DIGESTS.txt

Or, with no C++ build:

    bash tests/promptpack/build_pack.sh --mode <mode> --out packs/<mode>.txt

The two paths are byte-identical and the conformance [lane](https://stanmanwplan.github.io/PlasticFog/glossary/#lane) asserts it. **Record
the digest and the repository commit.** A pack is a moving artifact -- the
[capability snapshot](https://stanmanwplan.github.io/PlasticFog/glossary/#capability-snapshot) is regenerated from the live registry on every binary build
-- so a score without a digest is a score about nothing in particular.

### 2.2 FRESH CONTEXT PER REQUEST

**One request, one conversation, discarded afterwards.** No system prompt of your
own, no preamble, no coaching, and no carry-over from the previous request. A
model that has already seen three of these requests is not the model the pack was
written for.

This is the single rule most likely to be broken by accident and the single rule
whose breach invalidates the most. If you are running fourteen requests against
four generators, that is fifty-six fresh contexts.

### 2.3 THE INPUT IS THE PACK'S EXACT BYTES PLUS THE REQUEST TEXT

Concatenate, in this order and with nothing else:

1. the whole of `packs/<mode>.txt`, byte for byte;
2. the request. Take **only** the request body from
   `tests/promptpack/eval/requests/<id>_<mode>_<shape>.md` -- everything between
   the `--- BEGIN REQUEST ---` and `--- END REQUEST ---` markers, and not the
   markers themselves. **Do NOT send the header table, the "what a correct
   answer must contain" section, the oracle, or the "what the scorer will check"
   section.** Those are the answer key.

Do not paraphrase the request, do not fix its typos, and do not add "please
return JSON". The pack already says what the response protocol is; whether the
model follows it is part of what is being measured.

### 2.4 SAVE THE RAW RESPONSE AS `attempt1`

Verbatim, exactly as the model returned it, into

    <candidates>/<generator>/<mode>/<request>/attempt1.json

**If the model wrapped its JSON in a markdown fence or wrote prose around it,
SAVE THAT.** Do not strip it. The pack says "no prose outside it, no markdown
fences around it, no commentary before or after", so a fenced answer is a
finding, and the scorer will report it as an envelope failure. Stripping it would
delete the measurement.

**THE HUMAN NEVER EDITS A CANDIDATE.** Not to fix a comma, not to remove a
fence, not to correct an obvious typo. An edited candidate is a candidate the
model did not produce, and a score over edited candidates measures the editor.

### 2.5 RUN THE GATES AND FEED THE REPORT BACK, AT MOST THREE TIMES

Extract `payload.document` and run both gates in order:

    build/pf_App --problem <doc> --source-root <staged> --dry-run
    build/pf_App --problem <doc> --source-root <staged> --dry-run --deep

If the document is deep-valid, that request is done. If it is not:

1. Save the report **verbatim** as `attemptN.report.txt`.
2. Send the report **verbatim** back to the model, in the same conversation, with
   no commentary of your own. Not "you got X wrong", not "try changing Y" -- the
   report and nothing else. The repair protocol in the pack is what tells the
   model how to read it, and whether it can is part of what is being measured.
3. Save the reply as `attempt<N+1>.json`.

**AT MOST THREE REPAIRS.** So at most four attempts per request. A request with
no deep-valid attempt by `attempt4` is recorded as a FAIL at 4 and left there.
Do not give it a fifth round, do not hint, and do not start over.

The bounded-retry contract is the CALLER's, and here you are the caller. The pack
tells the model not to announce a retry budget and not to ask for another
attempt; if it does either, that is a finding for the memo, not a reason to grant
one.

### 2.6 WHERE A CONSTELLATION IS AVAILABLE, RUN THE AGREEMENT PROTOCOL

Put the request's hand oracle in `oracle.txt` beside the attempts, and let the
scorer do it:

    tools/authoring_eval/score.sh <candidates> --agree

It runs `tests/e2e/run_document.sh --problem <doc> --source-root <dir> --expect
<oracle> --agree` on the first deep-valid attempt of each request. Three lines
come back and you want all three to say the same number.

**An `agree=no` is not automatically the candidate's fault.** The lane prints the
diagnosis itself: if the MONOLITH reproduces the oracle and the run does not,
that is a **runtime limit** of this build, and the limits are named and pinned
in `promptpack/core/core_protocol.md` section 6; if the monolith does not reproduce
the oracle, the candidate's document is at fault. Two of the fourteen requests are
flat Benders over two children; that shape runs to its oracle
(`known_limit_benders_aggregate_stall` reaches 17.0), so a disagreement there is
read by the same diagnosis as any other. **Record which side of the
diagnosis the disagreement fell on.**

### 2.7 RECORD THE GENERATOR AND THE DATE

For each `<generator>` directory, write a `GENERATOR.md` beside it naming: the
model and its version string, the interface it was driven through, every setting
that was not the default (temperature, reasoning effort, tool access -- whatever
the interface exposes), the date in UTC, and the pack digest from step 2.1.

A generator is a *configuration*, not a vendor. The same model at two
temperatures is two generators and gets two directories.

---

## 3. THE LAYOUT THE SCORER EXPECTS

    <candidates_dir>/
      <generator>/
        GENERATOR.md
        <mode>/
          <request>/
            attempt1.json           the raw envelope, verbatim
            attempt1.report.txt     the report fed back to produce attempt2
            attempt2.json
            attempt2.report.txt
            attempt3.json
            attempt4.json
            base.document.json      PATCH requests only: what the update targets
            oracle.txt              one number, the request's hand oracle

Then:

    tools/authoring_eval/score.sh <candidates_dir> [--agree]

It prints one table and one histogram and writes `summary.md`. Its README is
`tools/authoring_eval/README.md`.

**The patch requests need one more thing.** `PA-1` supplies its own reference
definition inside the request file: extract the fenced JSON block and save it as
`base.document.json`. `PA-2` is built against **the same generator's own
deep-valid answer to `MF-2`** -- so run `MF-2` first, save its deep-valid document
as `PA-2`'s `base.document.json`, and paste that same document into the `PA-2`
conversation as the active definition. If that generator never reached a
deep-valid `MF-2`, record `PA-2` as **blocked** for that generator and do not
substitute another generator's answer.

---

## 4. WHAT THE NUMBERS DESCRIBE, AND WHAT THEY DO NOT

**They describe:**

* how often a model given this pack produces a **structurally valid envelope** on
  the first try;
* how often that envelope carries a document the **codec** accepts on the first
  try;
* how often the **reviewer** accepts it on the first try;
* how many rounds of fed-back report it takes to get there, and how often three
  are not enough;
* **which codes** the failures land on, which is the actionable half: a code that
  dominates the histogram is a place the pack's text is not doing its job;
* where a [constellation](https://stanmanwplan.github.io/PlasticFog/glossary/#constellation) was available, how often the decomposition **agreed with
  its own monolith**.

**They do NOT describe:**

* **Whether the model wrote the problem the request meant.** `deep-valid` is
  compile-and-stage, not solve. `agree=yes` says the decomposition solved the
  problem the candidate wrote. Only the hand oracle catches a candidate that
  modeled the wrong thing, and only where an oracle is derivable.
* **A ranking of models.** They are a fact about *this pack*, *this build*, and
  *these fourteen requests*. A different pack version measures a different thing,
  which is why the digest is recorded.
* **Anything about a mode with one request in it.** Each of the fourteen
  requests is the only one in its mode-and-shape cell. A cell of one is an observation, not
  a rate, and the memo must not report it as a percentage.
* **Whether the pack earns its length.** `prompt_pack.md` records
  that the `natural_language` bundle is four times its former size and that
  nothing in the conformance target reads the growth. This protocol measures
  whether the pack WORKS, not whether it is minimal. A minimization study would
  vary the pack, and this one holds it fixed.
* **Anything at all, if the fresh-context rule was broken.** Say so and discard
  the affected cell rather than reporting it with a caveat.

---

## 5. HOW THE NUMBERS ENTER THE CLOSE MEMO

The close memo records them, and the shape is fixed here so that the running is not
also a design exercise:

1. **The table**, by generator x mode, exactly as `score.sh` prints it: N,
   envelope-valid, first-pass codec, first-pass deep, mean attempts to deep,
   FAIL-at-4, agree=yes.
2. **The per-code histogram**, over every attempt of every request, with the
   `cause=` token carried on a `zimpl.compile_failed`.
3. **The generator table**: for each generator, its `GENERATOR.md` contents --
   model, version, interface, non-default settings, UTC date, pack digest,
   repository commit.
4. **Every `agree=no`, classified** by which side of the lane's own diagnosis it
   fell on: runtime limit, assembler, or document.
5. **What was NOT run**, named: any generator x mode cell with no attempts, any
   request recorded blocked, and any `agree=skip` with its reason.
6. **The findings the histogram supports**, and only those. A code that appears
   once is an anecdote. A code that dominates one mode and not another is a
   statement about that mode's text.

The raw envelopes stay outside the tree. **What lands in the repository is the
memo**, and the memo is a record of measurements taken elsewhere -- the same
treatment the campaign gives every number it did not compute in a lane.

---

## 6. THE CHECKLIST

* [ ] Pack built per mode; digest and repository commit recorded.
* [ ] `GENERATOR.md` written for every generator directory.
* [ ] One fresh context per request. Fifty-six for fourteen requests over four
      generators.
* [ ] Input is the pack's exact bytes plus the request body only. No header, no
      answer key, no oracle.
* [ ] Raw response saved as `attempt1.json`, verbatim, fences and all.
* [ ] Reports saved as `attemptN.report.txt` and fed back **verbatim**, with no
      commentary.
* [ ] At most three repairs. No fifth attempt.
* [ ] No candidate edited by a human, for any reason.
* [ ] `base.document.json` in place for `PA-1` and `PA-2`; `PA-2` blocked where
      that generator's `MF-2` never reached deep-valid.
* [ ] `oracle.txt` in place where the request carries a hand oracle.
* [ ] `score.sh` run; `summary.md` kept beside the candidates.
* [ ] Every `agree=no` classified against the lane's own diagnosis.

---

## Sources

* `promptpack/core/core_protocol.md` s2 (the two gates and their order), s7 (the
  [agreement](https://stanmanwplan.github.io/PlasticFog/glossary/#agreement) protocol and what an `agree=no` means), s11 (the response protocol),
  and s6's known-limit table.
* `promptpack/repair/validation_repair_protocol.md` -- "the bounded-retry
  contract lives in the CALLER, not in you".
* `tests/promptpack/run_conformance.sh` -- the model-call grep, and the sentence
  it enforces: "Cross-model evaluation of the pack is a HUMAN activity and lives
  outside this repository."
* [`corpus.md`](../design/corpus.md) s8 and
  [`prompt_pack.md`](../design/prompt_pack.md) s7 -- the gap this protocol
  exists to close, stated by the two passes that could not close it.
* `tests/e2e/run_document.sh` -- `--expect`, `--agree`, and the runtime-limit
  diagnosis it prints.
* `tools/authoring_eval/score.sh` and its README -- the layout and the scoring.
