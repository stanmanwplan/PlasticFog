# LZ-3 -- a flat Zimpl model of a data centre, two halls of two racks

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `lz3_legacy_zimpl_nested_price` |
| **mode** | `legacy_zimpl` |
| **shape** | nested price / Dantzig-Wolfe at both levels |
| **request_id** | `eval_lz3_data_centre_racks` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 37.0**, and it is unique |

## What a correct answer must contain

* **THREE constraint families at three levels.** This evaluation requests
  `site_cap` at the root, each `hall_cap` at its hall mid, and `one_config` at
  each rack leaf. A flat root over four racks can preserve the same mathematics
  by holding `site_cap` and both `hall_cap` rows at the root, but it does not
  meet this evaluation's requested shape. Check the shape independently of
  whether all source constraints were retained.
* A hall root, two hall mids carrying both `priceSubproblem` and `priceMaster`,
  four rack leaves; `price_directed` / `dantzig_wolfe` at both levels;
  `authoring_convention` on every boundary.
* **Each mid needs its own children's ids** under the bare name `subprobs.data`,
  as a FILE at a distinct path with `distribution: all_nodes`, declared on that
  mid's children. This is the single most likely deep-gate refusal for this
  request.
* The same four forced changes as LZ-1, enumerated in `assumptions[]`, plus the
  markers added at BOTH master levels and reported in `warnings[]`.
* `dip` at the root and at each mid; `symphony` or `highs` at each leaf.

**KNOWN LIMIT.** See NL-3.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
One file, one solver, and it is getting slow. We want each hall planned on its
own box, with the site still holding the overall power cap. Please do not
rewrite the model.

```zimpl
set HALLS   := { "h1", "h2" };
set RACKS   := { "r1", "r2" };
set CONFIGS := { "dense", "light" };

param run_cost[HALLS * RACKS * CONFIGS] :=
  <"h1","r1","dense">  4.0, <"h1","r1","light">  9.0,
  <"h1","r2","dense">  5.0, <"h1","r2","light"> 10.0,
  <"h2","r1","dense">  6.0, <"h2","r1","light"> 11.0,
  <"h2","r2","dense">  7.0, <"h2","r2","light"> 13.0;

param run_power[HALLS * RACKS * CONFIGS] :=
  <"h1","r1","dense"> 3, <"h1","r1","light"> 1,
  <"h1","r2","dense"> 2, <"h1","r2","light"> 1,
  <"h2","r1","dense"> 3, <"h2","r1","light"> 1,
  <"h2","r2","dense"> 2, <"h2","r2","light"> 1;

param hall_power[HALLS] := <"h1"> 3, <"h2"> 3;
param site_power := 5;

var set_to[HALLS * RACKS * CONFIGS] binary;

minimize operating_cost:
  sum <h,r,c> in HALLS * RACKS * CONFIGS: run_cost[h,r,c] * set_to[h,r,c];

subto site_cap:
  sum <h,r,c> in HALLS * RACKS * CONFIGS: run_power[h,r,c] * set_to[h,r,c]
    <= site_power;

subto hall_cap:
  forall <h> in HALLS:
    sum <r,c> in RACKS * CONFIGS: run_power[h,r,c] * set_to[h,r,c]
      <= hall_power[h];

subto one_config:
  forall <h,r> in HALLS * RACKS: sum <c> in CONFIGS: set_to[h,r,c] == 1;
```
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, a THREE-level decomposition and the forced changes in `assumptions[]` |
| **codec** | exits 0. `zimpl.mid_missing_inner_subprob_ids`, `zimpl.marker_pairing` and `topology.level_mismatch` are the likely first refusals |
| **deep** | exits 0 |
| **agree** | runnable. Put `37.0` in `oracle.txt` |

## Disjointness

No golden is `legacy_zimpl` nested price. Golden 7 is `legacy_zimpl` flat price
over a dispatch model; golden 3 is nested price in `natural_language` with one
mid. Nothing in the corpus involves halls, racks, configurations or a power cap.
