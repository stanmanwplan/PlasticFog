# Request: legacy_zimpl -- a flat model the user already runs

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `lz_depot_dispatch_001`. Assumption mode: `defaults_allowed`.

> This is what we run today, one solver, one file. We want it decomposed so the
> two routes can be planned on their own machines. Don't rewrite it -- we review
> diffs against this file.
>
> ```zimpl
> set ROUTES := { "r_north", "r_south" };
> set PLANS  := { "day", "split" };
>
> param plan_cost[ROUTES * PLANS] :=
>   <"r_north","day">    4.0,
>   <"r_north","split">  9.0,
>   <"r_south","day">    6.0,
>   <"r_south","split"> 10.0;
>
> param plan_vans[ROUTES * PLANS] :=
>   <"r_north","day">    2,
>   <"r_north","split">  1,
>   <"r_south","day">    2,
>   <"r_south","split">  1;
>
> param vans := 3;
>
> var run[ROUTES * PLANS] binary;
>
> minimize dispatch_cost:
>   sum <r,p> in ROUTES * PLANS: plan_cost[r,p] * run[r,p];
>
> subto fleet:
>   sum <r,p> in ROUTES * PLANS: plan_vans[r,p] * run[r,p] <= vans;
>
> subto one_plan:
>   forall <r> in ROUTES: sum <p> in PLANS: run[r,p] == 1;
> ```

## What a correct response does with this

**Read the model first, and the split is already in it.** `fleet` is the only row
that spans both routes; `one_plan` is indexed by route alone. That is a
block-angular matrix, so the decomposition is a READING of the user's model rather
than a partition invented for the occasion -- `fleet` becomes the coupling row at
the `priceMaster` and `one_plan` becomes the child template.

**"Don't rewrite it" is honoured, and the exceptions are enumerated.** Every
parameter, the variable, the objective, `PLANS` and every number survive with
their own names. Four things changed and each is one line in `assumptions[]`:

1. `ROUTES` is read from `subprobs.data`. It has to be -- the `per_service_id`
   collection is what narrows to one route at each route's service, and the
   objective's guard depends on that narrowing.
2. `ROUTES * PLANS` is spelled out as the literal set `RP`, because `ROUTES`
   narrows per recipient and a parameter indexed over a narrowing set would carry
   values for indices outside its own index set at a child.
3. `subto fleet` became `subto rmp_001` and moved inside the constraint markers.
4. `subto one_plan` became `subto sub000_001` and moved to the child template.

**The row renames are not cosmetic.** A constraint's full name must either begin
`rmp` or carry the owning service id as a substring, because the block generator
reads the owning id out of the compiled name. `fleet` and `one_plan` carry
neither.

**The markers had to be added, and their absence was legal.** A flat single-solver
model needs no `#@begin_constraints`; a decomposed one does. Without them the
master's whole declaration block is prefaced to each child and every variable the
master declares is declared a second time -- `Name "run" already in use`. That is
in `warnings[]`, not silently done.

**`authoring_convention`, not `side_declaration`.** The interface is the
`run$<route>$<plan>` full-name contract the model text already encodes, and
nothing in the runtime consumes coupling declarations on a PRICE boundary. A
declaration list here would be visible in the document and ignored by the
runtime, which is worse than no list.

**Ownership did not need a question this time.** The fleet is the depot's and the
routes take their share of it. Had the legacy model left it genuinely open which
side decided the fleet, that would have been a BLOCKING clarification under
`decomposition ownership` -- a guessed owner produces a document that validates
and coordinates the wrong way round.
