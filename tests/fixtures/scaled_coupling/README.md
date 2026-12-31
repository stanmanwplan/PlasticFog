# `scaled_coupling` -- a master, one leaf, one coupling row with a coefficient of 2e8

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

## The problem

```
minimize    10 z
subject to  200,000,000 x + z = 1      (the master's coupling row)
            0 <= x <= 1                (the leaf's column, service 10048)
            z >= 0                     (the master's own column)
```

The optimum is **0**: `x = 5e-9`, `z = 0`. Every valid lower bound is therefore at most 0.

## Why it exists

At the compact LP's optimal prices the row's dual is 0, so the leaf's pricing objective is `0 x`: every point of
the leaf ties, and the leaf may answer `x = 0`. A slice of `5e-9` is below the size an entry keeps on its way into a
master's column, so the master is seeded with the leaf's origin and stands at `z = 1`, cost **10** -- ten above the
optimum, on a point that is feasible. A round priced at those prices then has nothing that improves.

That is the state in which a master must not take its own objective for a bound: the round's bound is the Lagrangian
value at the prices the round is priced at, `L(u*) = 0`, whatever the child's answer claims. The lanes over this
document (`pf_e2e_override_round_bound`, `pf_e2e_override_round_blank`) hold that with a child that answers its price
as truncated with its bound beside it, and with a child whose answer carries no proof word (the test hook
`PF_TEST_FAULT_PRICE`, `docs/configuration/correctness_contract.md`, section 7).

## What the run publishes

`feasible`, objective 10, **bestBound 0**. The optimal point itself is not published: a column entry of `5e-9`
recomposed from the master's weights is below the solver library's own entry size (1e-6), the point DIP offers has
`x = 0, z = 0`, and the point check refuses it on the coupling row (residual 1). The answer is the honest one for this
scaling: a checked point, and a valid bound below it.
