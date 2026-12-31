# Request: natural_language -- the mixed shape, price over Benders

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `nl_plant_cells_001`. Assumption mode: `defaults_allowed`.

> Two things are going on and head office keeps trying to model them as one.
>
> At the top: we can staff two night-shift slots and no more. Our automated
> line quotes us a mode -- m1 at 2, which needs both slots, or m2 at 6, which
> needs none. A second unit, the manual leaf line, quotes l1 at 1 for one slot
> or l2 at 3 for none. Both have to quote something.
>
> Underneath the automated line there are two robot cells. The line hands each
> cell a capacity block or it does not. Mode m2 is the mode that opens both
> cells; m1 opens neither. Cell 1 has to move three units a shift and can only
> produce one on its own, so without a block it simply cannot run. Cell 2 is
> the same story at four units. There is no penalty for a cell falling short --
> it either runs or it does not.
>
> Head office should be planning night shifts, not robots. Keep the two apart.

## What a correct response does with this

**Two kinds of decision, two levels, and a mid where they meet.** The plant is
pricing units that compete for a shared night budget -- `price_directed` /
`dantzig_wolfe`. The line is allocating capacity and then finding out whether the
cells can live with it -- `resource_directed` / `benders`. The line is the MID: a
`priceSubproblem` upward, a `resourceMaster` downward. Five nodes, four
boundaries.

**"Keep the two apart" is a constraint the shape satisfies by construction.** The
plant's model mentions no cell, no capacity and no recourse, and there is no
authoring hook where a child's paradigm could be written even if the user had
wanted it written. The plant prices both its children through the identical path.

**The recourse is PURE FEASIBILITY, and the prose says so:** "there is no penalty
for a cell falling short -- it either runs or it does not." That is exactly what
this build requires under a price parent. `pf_theta` is declared, the cuts arrive
and are installed, and it carries a ZERO objective coefficient. A non-zero one
would fold the line's own recourse cost into the price it quotes the plant, at a
weight no document states, and `boundary.recourse_cost_not_supported` refuses it.

**Why this is a composition test.** At the plant's level alone the answer is
`(m1, l2)` at 5.0. Mode m1 hands neither cell a block, so both cells are
infeasible -- for reasons that live two levels down in models the plant never
receives. The cells answer with feasibility cuts, the line stops advertising m1,
and the true optimum is `(m2, l1)` at 7.0. A mid that ignored its cells would
report 5.0 confidently, with every participation count green.

**The mid's two halves share a service id** by the one-service rule, and its
price-subproblem half reuses the plant's own child template -- from the plant's
side it is an ordinary child.

**All of the mid's child boundaries carry the same paradigm.** One node mastering
some children price-directed and others resource-directed is refused as
`topology.mixed_downward_paradigms`, so that was never an option.
