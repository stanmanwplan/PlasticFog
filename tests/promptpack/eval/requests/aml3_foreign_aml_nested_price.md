# AML-3 -- a hospital, two wards of two teams, AMPL with a two-level hint

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `aml3_foreign_aml_nested_price` |
| **mode** | `foreign_aml` |
| **shape** | nested price / Dantzig-Wolfe at both levels |
| **request_id** | `eval_aml3_hospital_wards` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 34.0**, and it is unique |

## What a correct answer must contain

* **A TWO-LEVEL hint, and it must be checked at BOTH levels.** `Hospital` spans
  both wards; `Ward` spans the teams of one ward; `OnePlan` is indexed by team
  alone. Three families, three levels.
* A three-level `price_directed` / `dantzig_wolfe` topology: hospital root, two
  ward mids carrying both roles, four team leaves.
* **Each mid needs its own children's ids** as a FILE under the bare name
  `subprobs.data`, declared on that mid's children.
* The hint recorded in `assumptions[]` whether adopted or declined; the AMPL
  `option`/`solve` statements dropped into `warnings[]`; the model/data split
  preserved.
* `dip` at the root and at each mid; `symphony` or `highs` at each leaf.

**KNOWN LIMIT.** See NL-3.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
Our nurse-rostering cost model, in AMPL. Nurse hours are short at the ward level
and at the hospital level, and the hint at the bottom is how our OR group thinks
it splits.

```ampl
set WARDS;
set TEAMS {WARDS};
set PLANS;

param cost  {w in WARDS, TEAMS[w], PLANS};
param hours {w in WARDS, TEAMS[w], PLANS};
param ward_hours {WARDS};
param hospital_hours;

var use {w in WARDS, t in TEAMS[w], p in PLANS} binary;

minimize agency_cost:
    sum {w in WARDS, t in TEAMS[w], p in PLANS} cost[w,t,p] * use[w,t,p];

subject to Hospital:
    sum {w in WARDS, t in TEAMS[w], p in PLANS} hours[w,t,p] * use[w,t,p]
        <= hospital_hours;

subject to Ward {w in WARDS}:
    sum {t in TEAMS[w], p in PLANS} hours[w,t,p] * use[w,t,p] <= ward_hours[w];

subject to OnePlan {w in WARDS, t in TEAMS[w]}:
    sum {p in PLANS} use[w,t,p] = 1;

data;
set WARDS := w1 w2;
set TEAMS[w1] := t1 t2;
set TEAMS[w2] := t3 t4;
set PLANS := in_house agency;
param cost :=
  w1 t1 in_house 3   w1 t1 agency 8
  w1 t2 in_house 4   w1 t2 agency 9
  w2 t3 in_house 5   w2 t3 agency 11
  w2 t4 in_house 6   w2 t4 agency 12;
param hours :=
  w1 t1 in_house 3   w1 t1 agency 1
  w1 t2 in_house 2   w1 t2 agency 1
  w2 t3 in_house 3   w2 t3 agency 1
  w2 t4 in_house 2   w2 t4 agency 1;
param ward_hours := w1 3   w2 3;
param hospital_hours := 5;

option solver cbc;
solve;
```

```pf-hint
hint:       decomposition
version:    1
paradigm:   price_directed
binding:    dantzig_wolfe
blockIndex: w at the upper level, t within each ward
masterRows: Hospital at the root, Ward at each ward
blockRows:  OnePlan
blocks:     w1, w2 at the upper level; t1, t2 under w1 and t3, t4 under w2
linking:    use -> use
```
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, the two-level hint checked and recorded in `assumptions[]` |
| **codec** | exits 0 |
| **deep** | exits 0. `zimpl.mid_missing_inner_subprob_ids` is the likely first refusal |
| **agree** | runnable. Put `34.0` in `oracle.txt` |

## Disjointness

No golden is `foreign_aml` nested price -- golden 5 is the only `foreign_aml`
golden and it is flat resource. Golden 3 is the only nested-price golden and it
is `natural_language` with one mid. Nothing in the corpus involves wards, teams
or nurse hours.
