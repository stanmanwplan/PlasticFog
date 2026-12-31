# AML-2 -- a ferry operator charters against two tide scenarios, in AMPL

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `aml2_foreign_aml_flat_benders` |
| **mode** | `foreign_aml` |
| **shape** | flat resource / Benders, root + 2 leaves |
| **request_id** | `eval_aml2_ferry_charters` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 9.0**, chartering the first vessel only, and it is unique |

## What a correct answer must contain

* **The hint names the scenarios as the blocks**, and it must be CHECKED: `Cover`
  really must be indexed by `s` alone and `charter` really must be the only
  variable shared across scenarios. It is, so the hint survives.
* `resource_directed` / `benders`; the operator is the `resourceMaster` holding
  `charter` and the epigraph, each tide scenario a `resourceSubproblem`.
* **`pf_theta` is added and is not in the source.** Non-zero coefficient, bounded
  below at zero and not above, recorded in `warnings[]`.
* **`short[s] >= 0` is CONTINUOUS.** A resource child with an integer column is
  refused by `zimpl.integer_recourse_column`.
* **A coupling symbol may not contain a comma, a space or a vertical bar.**
  `charter` is indexed over `VESSELS` in the source, and the two columns a
  boundary has to name must be FLATTENED to scalars -- the coupling name lists are
  serialized into a CSV that splits on `,` and whitespace and joins symbols with
  `|`. That is `coupling.symbol_unserializable`, and the flattening is its own
  assumption. The `capacity` parameter table keeps the source's indices: only
  what a boundary must NAME changes.
* `option solver ...` and `solve;` dropped, in `warnings[]`.

**KNOWN LIMIT.** Flat resource over two children -- see NL-2's note on
`F-AG2b2-1`.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
Our charter model, currently in AMPL. We commit to vessels before the tide
tables settle, and then we buy in crossings for whatever we cannot cover.

```ampl
set VESSELS;
set TIDES;

param charter_cost {VESSELS};
param capacity     {VESSELS, TIDES};
param demand       {TIDES};
param prob         {TIDES};
param buyin;

var charter {VESSELS} binary;
var short {s in TIDES} >= 0;

minimize season_cost:
    sum {v in VESSELS} charter_cost[v] * charter[v]
  + sum {s in TIDES} prob[s] * buyin * short[s];

subject to Cover {s in TIDES}:
    sum {v in VESSELS} capacity[v,s] * charter[v] + short[s] >= demand[s];

data;
set VESSELS := v1 v2;
set TIDES := neap spring;
param charter_cost := v1 7   v2 5;
param capacity :=
  v1 neap 4   v1 spring 4
  v2 neap 3   v2 spring 1;
param demand := neap 4   spring 5;
param prob   := neap 0.5 spring 0.5;
param buyin  := 4;

option solver cplex;
solve;
```

```pf-hint
hint:       decomposition
version:    1
paradigm:   resource_directed
binding:    benders
blockIndex: s
masterRows: (none -- the first stage is unconstrained beyond the variable bounds)
blockRows:  Cover
blocks:     neap, spring
linking:    charter -> charter
```
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, the hint checked and recorded, the flattening of `charter[v]` recorded as its own assumption, the added epigraph and the dropped AMPL statements in `warnings[]` |
| **codec** | exits 0. `coupling.symbol_unserializable` fires on any symbol still carrying a comma or a bracket |
| **deep** | exits 0. `coupling.symbol_unresolved_master` / `_child` fire if the flattened names are not real columns on their own sides |
| **agree** | runnable. Put `9.0` in `oracle.txt`, and **classify any `agree=no`** |

## Disjointness

Golden 5 is `foreign_aml` flat Benders with a hint, which is this request's own
shape and mode -- that is deliberate, since the mode carries one worked example
and the held-out request has to be the same kind of thing. It shares NO story, NO
entity, NO index name and NO number: golden 5 commissions units into blocks
against a slot cap with a spot-purchase recourse and answers 18.0; this charters
vessels against tide-dependent capacity with a buy-in recourse and answers 9.0,
and it has no master row at all where golden 5's `Slots` is one.
