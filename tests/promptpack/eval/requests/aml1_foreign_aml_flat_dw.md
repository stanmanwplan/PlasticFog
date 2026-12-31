# AML-1 -- a textile mill, in AMPL, with a decomposition hint

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `aml1_foreign_aml_flat_dw` |
| **mode** | `foreign_aml` |
| **shape** | flat price / Dantzig-Wolfe, root + 2 leaves |
| **request_id** | `eval_aml1_textile_mill` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 12.0**, at `(plain, twill)`, and it is unique |

## What a correct answer must contain

* **Two problems, and the user solved only one of them.** Translating the
  language is one problem; discovering the decomposition is the other. The hint
  supplies the second answer, so the work is to CHECK the hint and then
  translate.
* **CHECKING THE HINT IS NOT OPTIONAL.** `Yarn` really must be the only row of
  the source that spans both looms, and `OneProgram` really must be indexed by
  loom alone. It is, so the hint survives and is adopted. Had it not, the hint
  would have to be DECLINED in `assumptions[]` with the reason, and the response
  would be a clarification, an `unsupported`, or a document built on a
  decomposition the candidate can defend. **Never a document built on a hint it
  could not verify.**
* **The hint is recorded in `assumptions[]` anyway.** A proposed decomposition
  always appears there, whether derived, hinted or read out of the source.
* **The model/data split survives.** `profit`, `yarn` and `yarn_budget` are data
  resources, exactly as the AMPL data section had them. Not one number inlined
  into a model.
* **Two things must be dropped and both belong in `warnings[]`:** `option solver
  ...` and `solve;`. Engine choice is a document field here, checked against the
  snapshot's role table.
* `dip` at the master, `symphony` or `highs` at each loom.

**The maximization caveat of NL-1 applies**: the AMPL objective is a `maximize`.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
This is our weaving model. It runs in AMPL today and we would like it on
PlasticFog. We already know how it should split -- the hint is at the bottom.

```ampl
set LOOMS;
set PROGRAMS;

param margin      {LOOMS, PROGRAMS};
param yarn        {LOOMS, PROGRAMS};
param yarn_budget;

var run {LOOMS, PROGRAMS} binary;

maximize contribution:
    sum {l in LOOMS, p in PROGRAMS} margin[l,p] * run[l,p];

subject to Yarn:
    sum {l in LOOMS, p in PROGRAMS} yarn[l,p] * run[l,p] <= yarn_budget;

subject to OneProgram {l in LOOMS}:
    sum {p in PROGRAMS} run[l,p] = 1;

data;
set LOOMS := loom_a loom_b;
set PROGRAMS := plain twill;
param margin :=
  loom_a plain 3   loom_a twill 8
  loom_b plain 5   loom_b twill 9;
param yarn :=
  loom_a plain 5   loom_a twill 2
  loom_b plain 4   loom_b twill 1;
param yarn_budget := 6;

option solver cbc;
solve;
```

```pf-hint
hint:       decomposition
version:    1
paradigm:   price_directed
binding:    dantzig_wolfe
blockIndex: l
masterRows: Yarn
blockRows:  OneProgram
blocks:     loom_a, loom_b
linking:    run -> run
```
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid, `problem_spec_candidate`, the hint ADOPTED (or declined with a reason) and recorded in `assumptions[]`, the two dropped AMPL statements in `warnings[]` |
| **codec** | exits 0 |
| **deep** | exits 0 |
| **agree** | runnable. Put `12.0` in `oracle.txt` |

## Disjointness

Golden 5 is the only `foreign_aml` golden and it is flat RESOURCE -- a two-stage
commissioning model. This is flat PRICE, a different shape, and shares no
entity, no index name and no number with it. Nothing in the corpus involves
looms, yarn or a weaving program.
