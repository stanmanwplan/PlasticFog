# MF-3 -- a container yard, two zones of two lanes, given as a formulation

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `mf3_mathematical_form_nested_price` |
| **mode** | `mathematical_form` |
| **shape** | nested price / Dantzig-Wolfe at both levels |
| **request_id** | `eval_mf3_container_yard` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 32.0**, and it is unique |

## What a correct answer must contain

* **TWO levels of linking row, and they are the whole point.** `yard` spans both
  zones; `zone` spans the two lanes of one zone; `one_plan` is indexed by lane
  alone. Three families, three levels: the yard row at the root, each zone row at
  that zone's mid, each lane row in a leaf template.
* A three-level `price_directed` / `dantzig_wolfe` topology: yard root, two zone
  mids each carrying both `priceSubproblem` and `priceMaster`, four lane leaves.
* **Each mid needs its own children's ids under the bare name `subprobs.data`**,
  as a FILE at a distinct path with `distribution: all_nodes`, declared on that
  mid's children.
* The index substitutions -- zone and lane values becoming service ids -- and the
  two distribution guards recorded, as in MF-1.
* `dip` at the root and at each mid; `symphony` or `highs` at each leaf.

**KNOWN LIMIT.** See NL-3: nested price is proved, and
`known_limit_mid_infeasible_mode` is the condition under which it does not
finish.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
Our container yard handling model. Two zones, two lanes in each zone, and crane
hours are short at both the zone level and the yard level.

    minimize   sum_{z in Z} sum_{l in L_z} sum_{q in Q} c_{z,l,q} x_{z,l,q}

    subject to sum_{z in Z} sum_{l in L_z} sum_{q in Q} h_{z,l,q} x_{z,l,q} <= H   (yard)
               sum_{l in L_z} sum_{q in Q} h_{z,l,q} x_{z,l,q} <= Hz    for z in Z  (zone)
               sum_{q in Q} x_{z,l,q} = 1                     for all z, l in L_z   (one_plan)
               x_{z,l,q} in {0,1}

    Z    = { z1, z2 }
    L_z1 = { l1, l2 }        L_z2 = { l3, l4 }
    Q    = { A, B }
    H    = 5        Hz = 3   for both zones

    c = { (z1,l1,A) 3, (z1,l1,B) 8, (z1,l2,A) 4, (z1,l2,B) 9,
          (z2,l3,A) 5, (z2,l3,B) 10, (z2,l4,A) 6, (z2,l4,B) 10 }
    h = { (z1,l1,A) 3, (z1,l1,B) 1, (z1,l2,A) 2, (z1,l2,B) 1,
          (z2,l3,A) 3, (z2,l3,B) 1, (z2,l4,A) 2, (z2,l4,B) 1 }

Cheapest handling plan for the shift, please.
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, a THREE-level decomposition in `assumptions[]` |
| **codec** | exits 0 |
| **deep** | exits 0. `zimpl.mid_missing_inner_subprob_ids` and `zimpl.constraint_region_scope` are the likely first refusals |
| **agree** | runnable. Put `32.0` in `oracle.txt` |

## Disjointness

Golden 3 is the only nested-price golden and it is `natural_language` with one
mid over a head office and a site. This is `mathematical_form`, two mids, and
shares no entity, no index name and no number.
