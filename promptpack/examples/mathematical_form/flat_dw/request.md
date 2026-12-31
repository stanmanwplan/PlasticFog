# Request: mathematical_form -- a block-angular formulation

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `mf_foundry_plans_001`. Assumption mode: `defaults_allowed`.

> This is our melt-plan model. Two furnaces, one power cap. Run it on
> PlasticFog.
>
>     minimize   sum_{k in K} sum_{p in P_k} c_{k,p} x_{k,p}
>
>     subject to sum_{k in K} sum_{p in P_k} a_{k,p} x_{k,p} <= b     (budget)
>                sum_{p in P_k} x_{k,p} = 1          for all k in K   (one_plan)
>                x_{k,p} in {0,1}
>
>     K   = { A, B }
>     P_A = { p1, p2 }        P_B = { q1, q2 }
>     b   = 5
>     c   = { (A,p1) 2, (A,p2) 6, (B,q1) 3, (B,q2) 8 }
>     a   = { (A,p1) 4, (A,p2) 2, (B,q1) 3, (B,q2) 1 }

## What a correct response does with this

**Transcription, not invention.** The names survive: `K`, the `(k,p)` pairs, `c`,
`a`, `b` and `x` appear in the model spelled as the author spelled them. A reader
can hold the formulation beside the model and match them line for line.

**The two substitutions, both recorded.** `K`'s elements `A` and `B` become the
service ids `10058` and `10048`, because a block's identity in a PlasticFog
document IS its service id. And `one_plan` becomes `sub000_001`, because the
block generator reads the owning service id out of a row's full name and a row
carrying neither the `rmp` prefix nor a known id fails the setup. Both go in
`assumptions[]`; nothing else about the source moves.

**The decomposition is the author's own.** The budget row is the only row that
spans both blocks and every other row is confined to one: that is a
block-angular matrix, so the linking row goes to the `priceMaster` and each
block becomes a `priceSubproblem`. Nothing was partitioned by guesswork.

**The two guards are additions and are declared as such.** `with <k> in K` on
the objective and `with card(...) > 0` on the per-block row are requirements of
this runtime's distribution, not of the author's mathematics. They change
neither the feasible region nor the objective, and the response says so in
`warnings[]` rather than letting a reader discover them in the model text.

**What is not touched.** The sense, the coefficients, the right-hand side and
the constraint senses are the author's. The oracle -- 9.0 at `(p2,q1)` -- is a
property of the numbers as written.
