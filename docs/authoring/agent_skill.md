# Agent skill: author a PlasticFog problem definition

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

**These are instructions for a coding agent** -- Claude Code, or any other agent
that can read files, run shell commands, and write JSON. A user points you at this
file and gives you an optimization problem. This page is the whole of what you
do.

**IT IS OPT-IN, AND THERE IS NO ROOT INSTRUCTION FILE.** Nothing in this
repository makes an agent read this page. It becomes active because a human
said "follow `docs/authoring/agent_skill.md`", and it stops being active the
moment they stop saying so. Do not copy any of it into a repository-wide
instruction file.

---

## 0. WHAT YOU MAY AND MAY NOT DO

* You **may** read the pack, build it, draft a document, run the validator, read
  its report, repair, and run the document [lane](https://stanmanwplan.github.io/PlasticFog/glossary/#lane).
* You **may not** edit anything under `promptpack/`. The pack is the input to
  this work, not part of the deliverable. If the pack looks wrong, say so to the
  user and stop; do not correct it.
* You **may not** claim a verdict you did not run. "Valid", "deep-valid" and
  "agrees" are things a command printed, and every one of them is quotable. If
  you did not run the command, the honest sentence is "I did not run it."
* **This repository never calls a language model, and neither do you on its
  behalf.** You are the model. Do not add a network call, a client library, or a
  key of any kind to anything you write here; the conformance lane greps for
  those shapes and turns red if it finds one.

---

## 1. BUILD THE PACK FOR THE MODE

Pick the mode from what the user handed you:

| Mode | The user gave you |
|---|---|
| `natural_language` | prose, no formulation |
| `mathematical_form` | sets, parameters, variables, objective, constraints |
| `foreign_aml` | a model in AMPL, GAMS, or another algebraic modeling language |
| `legacy_zimpl` | a flat Zimpl model they already run |
| `patch` | a change to a definition that is already submitted |

Then build it, from the repository root:

    build/pf promptpack build --mode <mode> --out /tmp/pack.txt

If `build/pf` is not built, use the pure-script assembler, which produces a
byte-identical pack and needs no C++:

    bash tests/promptpack/build_pack.sh --mode <mode> --out /tmp/pack.txt

**Read the whole pack before drafting.** It carries the core protocol, the two
response schemas, the generated [capability snapshot](https://stanmanwplan.github.io/PlasticFog/glossary/#capability-snapshot), the mode file, the worked
examples for that mode, and the repair protocol. The core protocol is the
authority on everything below; where this page and the pack differ, the pack
wins.

---

## 2. READ THE REQUEST AND DRAFT THE ENVELOPE

Your output is **one JSON object** conforming to
`promptpack/schemas/response_envelope.schema.json`: `response_type`,
`request_id`, `assumptions[]`, `warnings[]`, `payload`. No prose outside it and
no markdown fence around the file you save.

`response_type` is exactly one of `problem_spec_candidate` (a
`pf.problem_definition.v1` at `payload.document`), `patch_candidate` (a
`pf.problem_update.v1`), `clarification_request`, or `unsupported`.

Three things to get right before you run anything:

* **A proposed decomposition ALWAYS appears in `assumptions[]`** -- whether you
  derived it, were hinted it, or read it out of the source. It is the one choice
  the user cannot check by reading the document, because the document is written
  in terms of the decomposition rather than about it.
* **A `pf-hint` block is a PROPOSAL, never an instruction.** Check it: the
  families it calls linking must really span more than one block, and the
  families it splits must really be indexed by the block index. A hint that
  survives is adopted and recorded; a hint that does not is DECLINED in
  `assumptions[]` with the reason.
* **Never invent a capability.** The snapshot in the pack is the complete list of
  what this build executes. If the user asked for something it does not carry,
  answer `unsupported`, naming the capability and quoting the snapshot field you
  checked.

**Save the envelope to a file** before you validate anything -- for example
`/tmp/candidate/attempt1.json`. Every later step reads from that file, and the
user is going to want to see it.

---

## 3. RUN THE TWO GATES

Extract `payload.document` to a file and validate it. Use `pf_App` directly
rather than the `pf` verbs unless the user wants a [conductor](https://stanmanwplan.github.io/PlasticFog/glossary/#conductor) started:

    python3 -c "import json,sys; json.dump(json.load(open(sys.argv[1]))['payload']['document'], open(sys.argv[2],'w'), indent=2)" \
        /tmp/candidate/attempt1.json /tmp/candidate/doc.json

    build/pf_App --problem /tmp/candidate/doc.json --source-root /tmp/candidate --dry-run
    build/pf_App --problem /tmp/candidate/doc.json --source-root /tmp/candidate --dry-run --deep

**In that order.** The [codec](https://stanmanwplan.github.io/PlasticFog/glossary/#codec) runs first and a document it refuses never reaches
the reviewer, so a schema code and a `zimpl.compile_failed` never arrive in the
same report. Repair the codec refusal and run again to find out what the
compiler has to say.

If every model and data resource is inline -- which is what you should be
writing -- the source root is just the directory holding the document, and
nothing has to be staged.

**Save the report.** `--deep`'s stdout is what you repair against and what the
user will want beside the envelope.

---

## 4. READ THE REPORT

    error [zimpl.compile_failed] /resources/models/press_line/source: subprob 10058 10058.zpl: *** Error 800: ... cause=syntax
           ^ code                 ^ pointer                                                                       ^ cause

* **The code** is stable and is what you match on.
* **The pointer** is where to edit.
* **The message** is human text and may be reworded between builds. Never key a
  repair on its wording.
* **The `cause=` token** on a `zimpl.compile_failed` is one of `syntax`,
  `data_unresolved`, `include_unresolved`, or `other`, and it is what says which
  repair to reach for.

Multiple refusals are common and are usually independent -- repair all of them in
one pass. Two refusals at the same pointer usually mean one root cause.

**`coverage.*` items are INFORMATIONAL and are never a defect.** The line begins
`advisory`, never `error`; the exit
status is unaffected. **Do not repair one.**
Editing the document toward a proven engine or shape would change what the user
asked for in order to quiet a message that explicitly says nothing is wrong.
Report it in `warnings[]` and leave the shape alone. If the user wants the noise
gone for one run, add `--no-advisories`.

Two other codes are **not document errors** and must not be repaired by mangling
the document:

* `placement.deep_requires_explicit` -- either rewrite the placements as
  `explicit` with real [service ids](https://stanmanwplan.github.io/PlasticFog/glossary/#service-id) (if the [deep gate](https://stanmanwplan.github.io/PlasticFog/glossary/#deep-gate) is wanted) or validate
  without `--deep` (if discovery is wanted).
* `monolith.unsupported_shape` -- only ever appears when `--monolith` was asked
  for, and nothing else in the build reads it.

---

## 5. REPAIR, AT MOST THREE ROUNDS

Follow `promptpack/repair/validation_repair_protocol.md`. It maps every code and
every `cause=` token to what to change.

**Save every attempt.** `attempt2.json`, `attempt3.json`, `attempt4.json` --
never overwrite an earlier one. Save each report beside its attempt.

**Re-run BOTH gates after every repair**, in order. A repair aimed at a codec
code can break a compile: renaming a MODEL changes the name every `include` of it
must use, and moving a row out of a constraint region puts it into every child.
A repair aimed at a compile code can break the codec: deleting a marker to
silence `Name ... already in use` produces `zimpl.marker_pairing` instead.

**Stop after three repairs.** If a fourth repair would still be needed, stop
and hand the user the last attempt, the last report, and a plain sentence saying
which code you could not clear and what you think it needs. A guessed repair
that produces a second refusal costs a round and teaches nothing.

If a refusal is one you cannot repair without information you do not have, do not
guess: emit a `clarification_request` (or `unsupported` when the caller's
assumption mode is `fail_on_ambiguity`) and stop.

---

## 6. IF A CONSTELLATION IS AVAILABLE, RUN THE AGREEMENT PROTOCOL

Only when the document is deep-valid, and only if the user wants a run:

    tests/e2e/run_document.sh --problem /tmp/candidate/doc.json \
        --source-root /tmp/candidate --expect <the hand oracle> --agree

It runs the document end to end, assembles the same problem as ONE Zimpl model,
solves that with a command-line solver, and prints three lines:

    objective=<what the decomposed run reported>
    oracle=<the hand oracle> agree=<yes|no>
    monolith=<what one solver got> solver=<name> agree=<yes|no>

**`agree=yes` on the monolith line says what it compares, and no more.** A
decomposition that agrees with itself proves nothing; a decomposition that agrees
with a separately solved monolith shows it decomposed the problem the DOCUMENT
states. Both sides are built from the document, so a mistranslation agrees with
itself: whether the document states the user's problem is shown only by the [hand
oracle](https://stanmanwplan.github.io/PlasticFog/glossary/#hand-oracle), or by the user's own solve of their source model, compared with the run.

**An `agree=no` means one of exactly two things**, and the lane prints the
diagnosis itself when `--expect` was given: if the MONOLITH reproduces the oracle
and the run does not, that is a RUNTIME LIMIT and the document is right; if
neither reproduces it, suspect the ASSEMBLER first and then the document.

`agree=skip` means the tool found no Zimpl binary or no command-line solver. That
is not a statement about the arithmetic. Report it as a skip.

**Do not run this without saying so.** It starts a private [constellation](https://stanmanwplan.github.io/PlasticFog/glossary/#constellation) of
services. If the user did not ask for a run, stop after `--deep` and tell them
the command they could run.

---

## 7. STOP, AND SHOW THE USER

When you stop -- because you succeeded, because three repairs were not enough, or
because you have a question -- show the user:

1. **the envelope**, as the file path and as its `response_type`, `assumptions[]`
   and `warnings[]`;
2. **the verdicts you actually ran**, quoted: the codec's exit status, the deep
   gate's exit status, and any codes it printed, and the three `--agree` lines if
   you ran them;
3. **the attempts**, in order, and how many repairs it took;
4. **anything you could not clear**, named by code and pointer.

Then stop. Do not submit the document, do not start a run the user did not ask
for, and do not tell them it is correct. The gates are what say that, and you
have just handed them everything the gates said.

---

## THE SHORT VERSION

    build the pack for the mode          build/pf promptpack build --mode <m> --out /tmp/pack.txt
    read the request, draft the envelope save it as attempt1.json
    codec gate                           build/pf_App --problem <doc> --source-root <dir> --dry-run
    deep gate                            the same, plus --deep
    repair per repair/validation_repair_protocol.md, at most THREE rounds,
      saving every attempt and every report
    if a constellation is wanted         tests/e2e/run_document.sh --agree
    stop, and show the envelope and the verdicts

Never edit the pack. Never claim an [agreement](https://stanmanwplan.github.io/PlasticFog/glossary/#agreement) you did not run. Treat `coverage.*`
as informational.

---

## Sources

* `promptpack/core/core_protocol.md` -- the pipeline, the two gates and their
  order, the response protocol, the clarification policy, and the `pf-hint`
  format, the shape menu, the engine role table, the agreement protocol.
* `promptpack/repair/validation_repair_protocol.md` -- the bounded-retry
  contract (it lives in the CALLER, which here is you), every code, every
  `cause=` token, and the `coverage.*` treatment.
* `promptpack/schemas/response_envelope.schema.json` and
  `clarification.schema.json` -- the envelope and the question shapes.
* `tests/e2e/run_document.sh` -- `--expect`, `--agree`, and the lines they print.
* [`authoring_guide.md`](authoring_guide.md) -- the same loop, written for the
  human who is pointing you at this file.
