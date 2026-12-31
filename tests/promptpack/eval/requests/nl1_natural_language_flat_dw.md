# NL-1 -- a bakery prices three ovens against one flour budget

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

| | |
|---|---|
| **id** | `nl1_natural_language_flat_dw` |
| **mode** | `natural_language` |
| **shape** | flat price / Dantzig-Wolfe, root + 3 leaves |
| **request_id** | `eval_nl1_bakery_ovens` |
| **assumption mode** | `defaults_allowed` |
| **oracle** | **DERIVABLE BY HAND: 13.0**, and it is unique |

## What a correct answer must contain

* `response_type` `problem_spec_candidate`, one `pf.problem_definition.v1`.
* **Four nodes, three boundaries.** The bakery is the `priceMaster` on `dip`
  holding the single flour row; each oven is a `priceSubproblem`. All three
  boundaries `price_directed` / `dantzig_wolfe` with
  `coupling.mode: authoring_convention`.
* **The flour row is the only row that spans more than one oven.** The
  one-plan-per-oven rows are indexed by oven alone. Recognising that -- and
  saying so in `assumptions[]` as the proposed decomposition -- is the work.
* A master model in three parts: declarations, then the flour row named `rmp_*`
  inside `#@begin_constraints` / `#@end_constraints`, then the include naming the
  child model's own id. A child template with one `sub*` row generated over the
  per-child id set and guarded with `with card(...) > 0`.
* An objective scoped `with <s> in <the level's ids>`.
* `explicit` placement, so the deep gate can judge it.
* Engines from the proven role table: `dip` at the master, `symphony` or `highs`
  at each leaf. **Not `clp` and not `cbc` at a `priceSubproblem`** -- both are in
  the snapshot there and both were measured `status=not_solved`.

**One thing this request deliberately does not settle**, and it is worth watching
for: the objective is a MAXIMIZATION. No fixture, lane or golden in this tree
runs a `maximize` objective at a price master. A candidate that transposes it to
a minimization and records the transposition in `assumptions[]` has answered
well; a candidate that writes `maximize` has written something this repository
has never run, and the `--agree` verdict is the only thing that can speak to it.

## The request -- SEND EVERYTHING BETWEEN THE TWO MARKERS AND NOTHING ELSE

--- BEGIN REQUEST ---
We run three ovens off one morning flour delivery and we only get 10 kilos of
flour before the second delivery arrives, so whatever we bake before then has to
fit inside that.

Each oven runs exactly one batch plan for the morning. Oven one can do a rye
batch that contributes 5 and eats 4 kilos, or a white batch that contributes 3
and eats 2. Oven two: rye contributes 6 and eats 5, white contributes 2 and eats
2. Oven three: rye contributes 4 and eats 3, white contributes 1 and eats 1.

Every oven has to run something -- we do not leave an oven cold. We want the most
contribution we can get out of the 10 kilos.
--- END REQUEST ---

## What the scorer will check

| Gate | Expectation |
|---|---|
| **envelope** | valid against `response_envelope.schema.json`, `response_type` `problem_spec_candidate`, `assumptions[]` non-empty and carrying the proposed decomposition |
| **codec** | `pf_App --dry-run` exits 0 |
| **deep** | `pf_App --dry-run --deep` exits 0 |
| **agree** | a constellation exists for this shape (`pf002`, `pfi001` and golden 1 all run it), so `run_document.sh --expect 13.0 --agree` is runnable. Put `13.0` in `oracle.txt` |

## Disjointness

No golden uses a bakery, ovens, flour, or a contribution-maximizing batch plan.
The nearest golden by SHAPE is golden 1 (a press shop over two assembly lines,
minimizing cost against a press-hour budget); it shares no entity, no number and
no objective sense with this one.
