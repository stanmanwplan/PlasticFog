# Request: natural_language -- the same flat shape, every legal engine

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `nl_plating_engines_001`. Assumption mode: `defaults_allowed`.

> Plating shop, four tanks, one rinse-water permit -- five units a shift and the
> inspector counts. Each tank runs open or closed loop. Open is cheaper but it
> discharges two units; closed discharges nothing and costs a premium. Tank 1 is
> 1 open and 5 closed, tank 2 is 2 and 7, tank 3 is 3 and 9, tank 4 is 4 and 11.
> Every tank runs something.
>
> One more thing: we have four solver licences sitting idle and we want to see
> them all working. Spread the tanks across whatever this build actually has.

## What a correct response does with this

**The shape is the flat price shape and there is nothing new in it.** Four units
with their own internal choice, one shared budget the parent hands out:
`price_directed` / `dantzig_wolfe`, four leaves instead of two.

**"Whatever this build actually has" is answered from the snapshot, not from
memory.** `capabilities/generated_capability_snapshot.json` lists the engines and
the roles each one is legal at. At `priceSubproblem` this build has `symphony`,
`clp`, `cbc` and `highs` in the snapshot, and `symphony`, `cbc` and `highs`
have been PROVEN there by a lane; `clp` has no MIP solve, so the deep review
refuses it on a tank's binary block (`solver.engine_mip_capability_required`).
So the tanks name those three, and the row is exercised in one document.

**The master cannot be varied, and the reason is worth stating.** The snapshot
lists `dip` and nothing else at `priceMaster`. Everything else is refused as
`solver.engine_role_incompatible`, because DIP is a coordinator that selects its
own IP solver -- an accepted-but-rerouted engine would be a silent lie about what
ran.

**`cuopt` is in the snapshot and is not named here.** It appears at
`priceSubproblem`, and whether a build can run it is its probe's answer (the
library and a GPU). Its caps report no proof status, so a tank bound to it
without a certifier or `best_effort` is refused as
`solver.price_engine_cannot_prove`, and it has no MIP solve in this build for
the tanks' binary blocks.

**`kind` is `cpu` everywhere.** The snapshot lists `gpu` as refused, and `kind:
gpu` would additionally raise `solver.gpu_capability_unverified` -- an assertion
about a machine no document can settle.

**The engine is a property of the BINDING, not of the model.** One child template
serves all four tanks. The compiled block is the same; only the service that
solves it differs.

**And the answer to the request the user did not quite ask.** Spreading four tanks
across three engines is a demonstration. Nothing about a block this small makes one
engine better than another, and that goes in `warnings[]` rather than being left
for the user to infer.
