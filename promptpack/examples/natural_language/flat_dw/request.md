# Request: natural_language -- flat price/DW over a shared bottleneck

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `nl_press_shop_001`. Assumption mode: `defaults_allowed`.

> Our press shop feeds two assembly lines, east and west. There is one press
> and it gives us four press-hours a shift, no more. Each line runs one shift
> pattern out of two: east can run its normal pattern for 3 and that eats 3
> press-hours, or a lean pattern for 7 that only needs 1. West is 4 for the
> normal pattern at 3 press-hours, or 9 for the lean one at 1 press-hour.
> Both lines have to run something every shift. Get us the cheapest pair.

## What a correct response does with this

**The shape.** Two units, each with its own internal choice, contending for one
shared budget the parent hands out. That is `price_directed` / `dantzig_wolfe`:
the shop is the `priceMaster` holding the single press-hour row, and each line
is a `priceSubproblem`. It is the flat shape -- a root over leaves, no mid.

**Why it is a decomposition at all.** Each line's own cheapest pattern eats 3 of
the 4 press-hours, so the two cheap patterns cannot both run. Independent solves
return an infeasible pair whose cost, 7, is better than the true optimum of 11
and unreachable. A run that failed to coordinate could not land on 11 by
accident, which is what makes this worth decomposing rather than solving flat.

**The models.** Two, both inline. The master carries the declarations, then the
coupling row inside `#@begin_constraints` / `#@end_constraints`, then the
include. The child template carries the one per-line row, named `sub000_001` so
the block generator can read the service id out of it. The master's include line
is `include "press_line.zpl";` -- the child model's own id in
`resources.models`, suffixed `.zpl`.

**Placement is explicit.** Deep validation cannot resolve a `query` placement,
so a document meant to be checked with `pf spec validate --deep` before
submission names its service ids.

**Coupling mode is `authoring_convention`.** The interface is the
`RUN$<line>$<pattern>` full-name contract the models already encode, and nothing
in the runtime reads coupling declarations on a price boundary.
