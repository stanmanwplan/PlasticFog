# NL-2 -- a warehouse operator sizes shelving before it knows demand

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `nl2_natural_language_flat_benders` |
| **mode** | `natural_language` |
| **shape** | flat resource / Benders, root + 2 leaves |
| **request_id** | `eval_nl2_warehouse_shelving` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 12.0**, at one unit of shelving at each site, and it is unique |

## What a correct answer must contain

* **A two-stage recognition.** Shelving is bought before demand is known; the
  overflow decision is taken after. That is `resource_directed` / `benders`: the
  operator is the `resourceMaster`, each site a `resourceSubproblem`.
* **`coupling.mode: side_declaration`**, with at least one `kind: variable`
  declaration per boundary naming a real `parentSymbol` and a real `childSymbol`,
  plus the declaration whose `couplingKey` is exactly `epigraph`. The epigraph is
  the master's own recourse variable, canonically `pf_theta`, bounded below at
  zero and **not** above.
* **The recourse must be CONTINUOUS.** Overflow storage is a continuous quantity,
  and a resource child with an integer column is refused by
  `zimpl.integer_recourse_column` -- the cuts are LP duals and an integer column
  makes them certify nothing.
* Engines: `cbc`, `clp` or `highs` at the `resourceMaster`; `clp` or `highs` at
  each `resourceSubproblem`. `cbc`, `symphony` and `dip` are refused at a
  `resourceSubproblem` by `problem.integer_resource_recourse`.
* The shelving cap that links the two sites is a FIRST-STAGE row and belongs at
  the master.

**The shape runs to its oracle.** This is flat resource over MORE THAN ONE
CHILD: every child sends its cut and the master's aggregate decides, so a round
where each child's own recourse is within the epigraph while their SUM exceeds
it closes (`known_limit_benders_aggregate_stall` runs to its oracle, 17.0). **A
`--agree` disagreement is read by the lane's own diagnosis**, which it prints
when `--expect` is given: the run's limit when the monolith reproduces the oracle
and the run does not, the candidate's document when the monolith does not.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
We lease two regional depots and we have to commit to shelving in each one before
we know what the season brings. Shelving comes in units. Each unit costs 3 and
holds 2 pallets. We can install at most 2 units in total across the two depots --
the fit-out crew has that much time and no more.

Once the season starts, whatever a depot cannot shelve goes into overflow
storage, and overflow costs 4 a pallet at either depot.

We think the season is a coin flip. In the good case the north depot sees 2
pallets and the south depot sees 1. In the bad case north sees 4 and south sees
3. Both cases are equally likely.

Size the shelving so the expected total cost -- what we pay for shelving plus what
we expect to pay for overflow -- is as small as we can make it.
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, the two-stage decomposition recorded in `assumptions[]` |
| **codec** | exits 0. A `side_declaration` list carrying only the epigraph is refused by `coupling.epigraph_only_boundary` |
| **deep** | exits 0. Both coupling symbols must be real columns of their own compiled models, or `coupling.symbol_unresolved_master` / `_child` fires |
| **agree** | runnable -- `pf004b` and the `foreign_aml` golden prove the shape. Put `12.0` in `oracle.txt` and **classify any `agree=no` against the lane's own diagnosis** before recording it |

## Disjointness

Golden 4 is the nearest by shape: leasing depot capacity and then buying haulage
for what it cannot cover. This request shares the two-stage IDEA -- which it must,
since the shape is the point -- and shares no entity, no scenario structure and no
number with it: golden 4 has one depot decision and a haulage recourse, this has
two sites, a joint fit-out cap and an overflow recourse under two equiprobable
demand scenarios.
