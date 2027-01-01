# Testing

This page describes how [speculative farming](../glossary.md#farming) is tested: the fixture-based
approach the tests rest on, the six end-to-end [lanes](../glossary.md#lane) that exercise the
machinery, and the discipline that decides what an assertion is allowed to say.
The [Test index](../quality/tests/index.md) and the inventories under it carry
the detail; this page says how the pieces fit.

## The fixture, and why it comes first

The tests for this machinery are built around one reference fixture, `pfe006`.
Its answers are **derived by hand, independently of the runtime**, and that is
the whole point: the fixture predicts the numbers the lanes then measure,
rather than recording what the runtime happened to do.

It is deliberately small (one price-directed master over two child blocks,
each choosing one option from its own list against one shared capacity row),
so that every quantity is checkable on paper. Its optimum, −61, is derived by
hand two independent ways (the full undecomposed problem through its
Lagrangian dual, and the Dantzig–Wolfe trace) and confirmed by three vendored
solvers on a hand-flattened single-model version. Its baseline round count at
K = 1, seven (two rounds of phase I and five of phase II), comes from the same
trace.

The instance is *shaped* rather than sampled. Its objective coefficients sum to
exactly zero, which removes a dependence on the C library's random number
generator inside the solver's own initialization and makes the initial
restricted master hand-derivable rather than machine-dependent.

That is what makes it a validation fixture and not a benchmark. Nothing about
it is representative of a large model, and it is not intended to be.

## The six lanes

| Lane | What it demonstrates |
|---|---|
| [`pf_e2e_pfe006-k1`](../quality/tests/lanes.md#pf_e2e_pfe006-k1) | the baseline: the fixture with no speculation stated anywhere. The hand-derived optimum in the hand-derived number of rounds, and not one farm stamp: the defaults-off check at lane level |
| [`pf_e2e_pfe006-farm`](../quality/tests/lanes.md#pf_e2e_pfe006-farm) | the column farm: four candidates per child. The farm schedule matches the one derived on paper, and the answer does not move |
| [`pf_e2e_pfe006-debt`](../quality/tests/lanes.md#pf_e2e_pfe006-debt) | deferred certification: nothing certified inline, every claim ledgered, and the terminal interception settling the ones that would otherwise have closed the run uncertified |
| [`pf_e2e_pfe006-sampled`](../quality/tests/lanes.md#pf_e2e_pfe006-sampled) | sampled certification: the draws are exactly the pinned ones, the settlement matches the one predicted on paper, and the [terminal invariant](../glossary.md#terminal-invariant) overrides sampling where it must |
| [`pf_e2e_pfe006-escalate`](../quality/tests/lanes.md#pf_e2e_pfe006-escalate) | audit failure and escalation: a child is made to claim it has nothing when it does. The lie is caught, the run escalates, and the true optimum is reached anyway |
| [the engine lanes](../quality/tests/lanes.md#runner-run_engines) | the engine matrix: the engine named on each binding is the engine that actually solved it, and the standing engine refusals still refuse |

Each lane pairs a document, a runner, and an assert script, and the lane
inventory is reconciled so that no lane, document, assert script, or ledger row
exists without the other three. A lane with no document, or a document no lane
runs, is treated as a defect in the inventory rather than an accident.

## How the premises are made reachable

Two of the lanes could not exist without [test hooks](../glossary.md#test-hook), and the reason is worth
stating because it bounds what those lanes show.

The engine both children bind, HiGHS, reports that it proves its own results. Every
emptiness claim it makes is therefore proven by the engine that made it, a
deferring policy would have nothing to defer, and the ledger would have nothing
to hold. The debt lanes set an environment hook that marks the named children's
claims unproven, putting them in the state they must be in to be ledgered at
all. The escalation lane goes further and suppresses a column the child
actually found, manufacturing a claim that is *false*, which is the only way
to exercise escalation without waiting for an engine to be wrong.

**The hooks are one-directional, and that is the design.** Nothing can force a
result to be marked proven, nothing can manufacture a certification, nothing
can suppress the terminal interception, and nothing can make a timeout settle a
claim. Every hook makes the system do *more* work and treat *more* claims as
suspect. The worst a hook can do to this build is fail a run loudly.

## What the assertions are allowed to be

Two rules shape every check.

**An expected value is derived independently of what it checks.** The numbers
the assert scripts check (claim counts and the rounds they arise at, farm stamps
and their thresholds, settlement totals, and the residual debt) are computed on
paper under the same admission inequality the runtime applies, and then
compared. A measured value that disagrees with one is a finding to stop on with
both numbers in hand. **An assertion adjusted to fit a runtime is a fabrication.**

**Recorded is not the same as asserted.** Some values are schedule-dependent
and are deliberately *recorded* rather than asserted, because pinning a literal
that a lawful implementation difference could move would be an invented
expectation. Those values are evidence about what happened, not expectations for what must happen next, and the gap that leaves is itself recorded as an open
question rather than hidden.

## What the lanes show about the rest of the system

Alongside their own subjects, these lanes carry the negative results that make
speculative farming safe to leave in the build.

A farmed exchange and a certify [rider](../glossary.md#rider) are **ordinary reduced-costs cycles**: no
new solver state and no new transition in the state-transition fixture. The
debt, sampled, and escalation lanes count zero rejected-command
records on every service's error stream, where the record is written; the
baseline and farm lanes, and six other engine lanes, look for them only on
the services' standard output, where it is not.
The farm and the certification policy add no message to the wire and no field
to the results envelope: their stamps and their ledger travel as log events.
They are off unless a document states them, and the lanes whose documents
state neither are held by the byte-stable matrix
([Test harness & fixtures](../quality/tests/harness.md#the-lane-taxonomy)).

**See also:** [Test index](../quality/tests/index.md) ·
[Test harness & fixtures](../quality/tests/harness.md) ·
[Using speculative farming](using.md)
