# Request: foreign_aml -- an AMPL two-stage model with a decomposition hint

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `fa_commissioning_001`. Assumption mode: `defaults_allowed`.

> Here is our commissioning model. It runs in AMPL today and we want it on
> PlasticFog. We already know how it should split -- the hint is at the bottom.
>
> ```ampl
> set UNITS;
> set BLOCKS;
>
> param comm_cost {UNITS, BLOCKS};
> param cover     {UNITS, BLOCKS};
> param demand    {UNITS};
> param spot_cost {UNITS};
> param spot_cap  {UNITS};
> param slots;
>
> var commission {UNITS, BLOCKS} binary;
> var spot {u in UNITS} >= 0;
>
> minimize total:
>     sum {u in UNITS, b in BLOCKS} comm_cost[u,b] * commission[u,b]
>   + sum {u in UNITS} spot_cost[u] * spot[u];
>
> subject to Slots:
>     sum {u in UNITS, b in BLOCKS} commission[u,b] <= slots;
>
> subject to Cover {u in UNITS}:
>     spot[u] + sum {b in BLOCKS} cover[u,b] * commission[u,b] >= demand[u];
>
> subject to SpotLimit {u in UNITS}:
>     spot[u] <= spot_cap[u];
>
> option solver cplex;
> solve;
> ```
>
> ```pf-hint
> hint:       decomposition
> version:    1
> paradigm:   resource_directed
> binding:    benders
> blockIndex: u
> masterRows: Slots
> blockRows:  Cover, SpotLimit
> blocks:     north, south
> linking:    commission -> cap
> ```

## What a correct response does with this

**Two problems, and only one of them was solved by the user.** Translating the
language is one problem; discovering the decomposition is the other. Here the
user supplied the second answer as a hint, so the work is to CHECK the hint and
then translate.

**Checking the hint is not optional.** `Slots` really is the only row of the
source that spans both values of `u`, and `Cover` and `SpotLimit` really are
indexed by `u` alone -- so the matrix separates the way the hint says. Had it
not, the hint would have been declined in `assumptions[]` and a clarification or
an `unsupported` response returned; a hint is a proposal, never an instruction.

**The hint is recorded in `assumptions[]` anyway.** A proposed decomposition
always appears there, whether it was hinted or derived. The user can see what was
adopted without diffing two models.

**One thing the hint did not settle, and the source could not.** The AMPL's
`commission[u,b]` is indexed, and a coupling symbol may not contain a comma, a
space or a vertical bar -- the coupling name lists are serialized into a CSV that
splits on `,` and whitespace and joins symbols with `|`. So the four columns the
boundaries have to name are FLATTENED to scalars, and that is recorded as its own
assumption. The `comm_cost` and `cover` parameter tables keep the source's
indices: only what a boundary must name changed.

**The model/data split survives.** `comm_cost`, `cover`, `demand`, `spot_cost`,
`spot_cap` and `slots` are all data resources, exactly as the AMPL data section
had them. Not one number is inlined into a model, so the same document runs
against a second data set without a new revision.

**`pf_theta` is added, and it is not in the source.** A Benders master holds the
second stage as an epigraph plus the cuts it receives. Its coefficient is
non-zero because the source's objective charged for the spot purchases.

**Two things were dropped and both are in `warnings[]`:** `option solver cplex`
and `solve;`. Engine choice is a document field here, checked against the
snapshot's role table -- `cbc` at the `resourceMaster`, `clp` and `highs` at the
`resourceSubproblem`s.
