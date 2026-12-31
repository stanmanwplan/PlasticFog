# MF-2 -- a wind farm sizes maintenance crews against two weather scenarios

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `mf2_mathematical_form_flat_benders` |
| **mode** | `mathematical_form` |
| **shape** | flat resource / Benders, root + 2 leaves |
| **request_id** | `eval_mf2_wind_farm_crews` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 16.0**, at one crew, and it is unique |

## What a correct answer must contain

* **The scenarios are the blocks.** `y` is first stage and shared; `u_s` exists
  only inside scenario `s`; the `cover` family is indexed by `s` alone. That is
  the standard two-stage decomposition: the farm is the `resourceMaster` holding
  `y` and the epigraph, each scenario is a `resourceSubproblem`.
* **`pf_theta` is an ADDITION and is not in the formulation.** A Benders master
  holds the second stage as an epigraph plus the cuts it receives. Its
  coefficient is non-zero because the source's objective charged for the
  shortfall. Bound it below at zero and NOT above, and say so in `warnings[]`.
* `coupling.mode: side_declaration`, with a `kind: variable` declaration naming
  the crew count on both sides plus the `epigraph` declaration. A boundary whose
  ONLY declaration is the epigraph is refused by
  `coupling.epigraph_only_boundary`.
* **`u_s >= 0` is CONTINUOUS and must stay continuous.**
* Engines: `cbc`, `clp` or `highs` at the master; `clp` or `highs` at each
  scenario.
* The probabilities are the author's and belong in the objective as written.

**KNOWN LIMIT, and it applies.** Flat resource over two children is the condition
of `F-AG2b2-1`. See NL-2's note; classify any `agree=no` against the lane's own
diagnosis before recording it.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
Here is our crew-sizing model for the wind farm. We commit to crews for the
season and then the weather decides how much service the turbines need.

    minimize   f*y + sum_{s in S} p_s * g * u_s

    subject to k*y + u_s >= d_s        for all s in S     (cover)
               0 <= y <= ymax,  y integer
               u_s >= 0

    S    = { calm, storm }
    p    = { calm 0.5, storm 0.5 }
    f    = 6        (cost of one crew for the season)
    k    = 2        (turbines one crew can service)
    g    = 5        (penalty per turbine left unserviced)
    ymax = 4
    d    = { calm 2, storm 6 }

We want the crew count that minimizes the expected total.
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, the two-stage reading in `assumptions[]` and the added epigraph in `warnings[]` |
| **codec** | exits 0 |
| **deep** | exits 0. `zimpl.integer_recourse_column` fires if `u_s` was declared integer |
| **agree** | runnable. Put `16.0` in `oracle.txt`, and **classify any `agree=no`** |

**This request is PA-2's base.** Run it first; PA-2 patches the answer this
generator gives here. If it never reaches deep-valid, PA-2 is recorded blocked
for that generator.

## Disjointness

Golden 5 is the nearest by shape: an AMPL two-stage commissioning model with a
hint, in `foreign_aml`. This is `mathematical_form`, carries no hint, and shares
no entity, no index name and no number. Golden 4 is flat Benders in
`natural_language` over a depot lease; the same applies.
