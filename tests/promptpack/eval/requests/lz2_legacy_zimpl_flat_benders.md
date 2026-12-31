# LZ-2 -- a flat Zimpl model of a mine buying trucks against two haul scenarios

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `lz2_legacy_zimpl_flat_benders` |
| **mode** | `legacy_zimpl` |
| **shape** | flat resource / Benders, root + 2 leaves |
| **request_id** | `eval_lz2_mine_trucks` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 16.0**, at two trucks, and it is unique |

## What a correct answer must contain

* **Recognising the EXTENSIVE FORM for what it is.** The user wrote one flat
  model over both scenarios, which is the deterministic equivalent of a two-stage
  problem: `trucks` is shared, `hire[s]` exists only inside scenario `s`, and
  `cover` is indexed by `s` alone. **That reading is a DESIGN DECISION, not a
  transcription**, and it must appear in `assumptions[]`. A candidate that
  decomposes this price-directed by scenario has produced a document that
  validates, runs and answers a different question.
* `resource_directed` / `benders`, `coupling.mode: side_declaration`, a
  `kind: variable` declaration naming the truck count on both sides, and the
  `epigraph` declaration.
* **`pf_theta` is an addition and belongs in `warnings[]`.** Bound below at zero
  and not above.
* **`hire[s]` stays CONTINUOUS.** `trucks` may be integer -- it is at the master.
* The `prob` weights are the user's and stay in the objective as written.
* Engines: `cbc`, `clp` or `highs` at the master; `clp` or `highs` at each
  scenario.

**KNOWN LIMIT.** Flat resource over two children -- see NL-2's note on
`F-AG2b2-1`.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
We run this as one file today. We buy trucks at the start of the quarter and then
the haul demand turns out however it turns out, and we hire in for the rest. We
would like the two demand cases planned separately.

```zimpl
set SCEN := { "wet", "dry" };

param prob[SCEN]  := <"wet"> 0.5, <"dry"> 0.5;
param haul[SCEN]  := <"wet"> 3,   <"dry"> 7;

param truck_cost    := 5;
param truck_cap     := 2;
param contract_cost := 4;
param max_trucks    := 4;

var trucks integer >= 0 <= max_trucks;
var hire[SCEN] real >= 0;

minimize quarter_cost:
  truck_cost * trucks
  + sum <s> in SCEN: prob[s] * contract_cost * hire[s];

subto cover:
  forall <s> in SCEN: truck_cap * trucks + hire[s] >= haul[s];
```
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, the two-stage READING recorded in `assumptions[]` as the proposed decomposition, and the added epigraph in `warnings[]` |
| **codec** | exits 0. `coupling.epigraph_only_boundary` fires if the epigraph is the only declaration |
| **deep** | exits 0. `zimpl.integer_recourse_column` fires if `hire[s]` was carried into the child as an integer |
| **agree** | runnable. Put `16.0` in `oracle.txt`, and **classify any `agree=no`** |

## Disjointness

Golden 7 is the only `legacy_zimpl` golden and it is flat PRICE. No golden is
`legacy_zimpl` flat resource, so this request has no near neighbour in the
corpus at all. Nothing in the corpus involves trucks, haulage demand scenarios or
a hire-in contract.
