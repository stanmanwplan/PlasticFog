# Engineering practices

This page describes the mechanisms behind the claims the rest of this
documentation makes: how an answer is checked against something other than the
system that produced it, how an answer that is wrong but looks right is caught,
what a canonical document promises about its bytes, and how the tree guards the
bytes of its own sources.

The thread running through all of them is a preference for evidence over
assertion. Where a claim could be either measured or stated, it is measured, and
where it cannot be measured yet, the gap is written down.

## An answer is checked against an independent value

**A decomposition that agrees with itself shows nothing.** Every end-to-end [lane](../glossary.md#lane)
compares the objective a run reports against a number, and if that number came
from the same reasoning that produced the model, the comparison is circular.

The answer is a monolith: the whole problem written out as one model (master
plus every child, the decomposition's internal variables removed, [linking
columns](../glossary.md#linking-column) renamed through the boundary's own declarations), then compiled with
the tree's Zimpl and solved with a command-line solver. For a nested price
document every master's compile unit is merged, root first; the root's unit
alone does not reach the known objective. The assembler is inert by
construction: no service, no [solver manager](../glossary.md#solver-manager), and no listener links it, and the
build file says why: "it is a CHECK, not a repair". Running it changes no
behavior.

An independent check is worth something only if it can disagree with the thing
it checks. A user can run the same comparison on their own document and gate on
it (`tests/e2e/run_document.sh --agree`; [Workflow
overview](../guide/workflow.md#the-agreement-protocol)), and a registered fast
test, `pf_MonolithOracle`, runs it on every document in the tree that records a
[hand oracle](../glossary.md#hand-oracle), with no [constellation](../glossary.md#constellation): it assembles the monolith through the
application's dry run, compiles it, solves it, and compares.

### Wrong, well-formed, and labeled optimal

The failure this project treats as the worst is not a crash. It is an answer
that is well-formed, plausible, and wrong: reported as `optimal`, with nothing
in the output to suggest otherwise.

Several mechanisms exist specifically to catch that class:

- An objective that leaks a sibling's columns, because its guard is missing,
  compiles cleanly and gives a wrong answer that reports `optimal`. The [deep
  gate](../glossary.md#deep-gate) refuses it, and it is the one such defect that only the deep gate sees
  ([Known issues](../known-issues.md#checks-that-only-the-deep-gate-makes)). A
  row that carries two children's [service ids](../glossary.md#service-id) would silently constrain one
  child and not the other; the deep gate refuses it, and so does the master as
  it sets up its model.
- An integer column in a resource subproblem is refused by name, because every
  cut from that subproblem comes from linear-programming duality: an integer
  column makes the cuts invalid rather than weak, and an invalid cut would be
  adopted as a constraint and the answer reported as optimal.
- Substitution is refused outright on a resource boundary: the master holds no
  copy of the child's recourse model, so a manufactured substitute would either
  exclude feasible allocations or bound nothing, and either would be reported
  as optimal. The resource default is abort instead, which is why pausing a
  resource-directed child ends its parent's solve.
- A substituted pricing path changes the solve status. Where a master prices
  a block on its own copy in place of a child that did not answer, the answer
  rests on a [stand-in](../glossary.md#stand-in) and claims no proof of the
  original problem: it reads `feasible` and `unproven` where the search says
  optimal, it names the services stood in for, and the application exits 10.
  What happened to each block is recorded as well, so that a caller can always
  tell a fully distributed answer from one that was partly solved centrally.

### A disagreement with a hand oracle is reported, not adjusted

The rule is short: **a hand oracle a runtime disagrees with is a finding to stop on with both
numbers, and an assertion adjusted to fit a runtime is a
fabrication.**

The document lane, which runs an arbitrary document end to end, is built around
that rule. Its asserter checks what is true of any correct run of any document
(the application exited 0, an envelope exists, the status is optimal, the
pricing is distributed, and no state machine rejected a command), and it
reports the comparison with the hand oracle as a line, `oracle=<value> agree=<yes|no>`,
rather than failing on it. Which side is wrong, the hand enumeration or the
runtime, is a judgment for a person to make, and an assertion that failed on a
disagreement would invite editing the expected value until the test passed.

## Byte stability is the default

Every additive field of the [problem definition](../glossary.md#problem-definition) is emitted only when set, so a
document produced before the field existed is produced identically after. A
content hash is an identity that other things in the system are keyed on, and
a schema change that moved those bytes would change identities without changing
meaning.

Inside a block the rule inverts and defaults *are* materialized, so that two
spellings of the same policy hash alike. The two rules compose: a block is
absent unless stated, and complete once stated.

## The encoding gate

No tracked source, script, or CMake file holds a byte above 127. One that
arrives in such a file (a Latin-1 copyright sign, a Windows-1252 apostrophe, or
the Unicode replacement character where an editing tool rewrote a sign) is
invisible in a normal diff review, where the line reads as it read before, so
the check is mechanical: `tests/tools/enc_gate.sh`.

The gate compares the count of bytes above 127 in every file under review
against the same count in the file's committed revision. It deliberately does not care *which* high
bytes a file holds, only that the inventory did not change, which catches three
distinct accidents at once: a copyright byte corrupted into a replacement
character, an over-correction in the other direction, and newly written prose
introducing typographic punctuation into a file that had none.

A captured output under `tests/fixtures/` that a `MANIFEST.sha256` above it
lists is judged by that manifest instead. A captured output is a byte-for-byte
record of what the runtime wrote, so if the model it came from carries a
typographic character, the capture must too, and its digest either matches what
was frozen or it does not. That is a stronger check than the byte count for
exactly those files: it also catches a change that adds no byte above 127.

## Where the mechanisms are

| Mechanism | Where |
|---|---|
| the monolith | `pf_App --dry-run --deep --monolith <file>` |
| the [agreement](../glossary.md#agreement) check on a user's document | `tests/e2e/run_document.sh --agree` |
| the agreement check on every recorded hand oracle | the fast test `pf_MonolithOracle` |
| the authoring conventions a compiler cannot see | the deep gate, `pf spec validate --deep` |
| the encoding gate | `tests/tools/enc_gate.sh` |

What each lane checks and what it compares against is on the [test
index](tests/index.md).
