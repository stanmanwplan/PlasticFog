# GPU-first solvers

This page is different from the others in the section: solvers of linear
programs (LP) and mixed-integer programs built first for the graphics
processing unit (GPU) are not an alternative to PlasticFog; they are the
**engine class PlasticFog embeds**. NVIDIA cuOpt is one of the engines this build carries.

## What they are

GPU-first solvers apply first-order methods (the cuPDLP research lineage and
its descendants) to linear programs, replacing basis factorization with cheap,
massively parallel operations. On large sparse problems, that can deliver very
fast approximate solves. See
[First-order LP & inexactness](../theory/first-order-lp.md) for why the method
suits the hardware.

## Where they overlap

They do not overlap; they compose. PlasticFog does not implement an LP
algorithm and has no ambition to. In this pre-release, a GPU-first solver has
two places inside PlasticFog. At the root, it solves the [gathered
model](../../glossary.md#the-gathered-model), the whole problem as one linear
program, and PlasticFog admits its point only within a tolerance that the
deployment names. The measurements show that this use pays on the trees of
4,096 and 8,192 devices (measured on the release commit). (See [The GPU in the
solution](../../gpu.md).) At a pricing call, it can be wrapped as a speculative
column farm, which did not pay on the trees measured (measured on an earlier
build).

## What PlasticFog adds

**An exactness contract around an engine that does not have one.** Used
standalone, a GPU-first solver gives you a fast approximate solve and a
termination status. At a pricing call inside PlasticFog, it is wrapped as a
speculative column farm: the master asks it for several candidate proposals per
round, re-verifies every one of them against the true reduced-cost vector
before any becomes a variable, and refuses to let it end the pricing loop.

At the root, PlasticFog admits a GPU engine's point only if every row and
every bound of the root's model holds within the tolerance that the deployment
names, `pf.oracle.point_contract`, with the row tolerance `pf.contract.row_tol`
beside it. The check is PlasticFog's own, never the engine's status word, and
the children then confirm the admitted point through exact pricing; only then
may the answer read `proven_under_contract`. (See [The contract did its
job](../../gpu.md#the-contract-did-its-job).)

The refusal is not a judgment about the solver. `cuopt` declares
`proofStatuses` false in its own adapter source because this build has not
measured that engine's termination vocabulary, and a status nobody has measured
is not a proof. Every emptiness claim it makes is therefore ledgered as [proof
debt](../../glossary.md#proof-debt) and settled by an engine entitled to settle it, with the accounting
visible ([Proof debt & certification](../theory/proof-debt.md)).

There is no build-time dependency on cuOpt anywhere in the tree. The adapter
compiles on every machine and a run-time probe decides whether the engine can
actually execute here.

## When to prefer the standalone solver

Prefer the solver on its own whenever you have a single large LP and want it
solved fast, and an approximate answer within your tolerance is the answer you
need. That is the case it is built for, and interposing a decomposition
framework would add coordination cost for nothing.

PlasticFog earns its place when the problem is structured, when the pricing
call is the bottleneck, and when an approximate answer is *not* acceptable as
the final word, because the framework is precisely the machinery that converts
fast-and-approximate into fast-and-certified.

*Comparison as described here reflects the landscape as of August 2026 and
remains subject to further verification.*
