# STATUS: RUNS TO ITS ORACLE

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This golden runs end to end through `tests/e2e/run_document.sh` to its oracle.

| | |
|---|---|
| Hand oracle in `problem.metadata` | **19.0** |
| Independent objective, solved monolithically | **19.0** -- CBC 2.10.13 and HiGHS 1.15.1, both Optimal |
| Verdict | the two AGREE |
| What the runtime does | the pricing loop closes: the campaign ends `optimal` at 19.0 in about six seconds, every leaf answering |
| Classification | `flat price` over FOUR leaves, finished |

**The shape.** `flat price` is a listed, executable row of the pack's shape menu,
and documents of this shape run to their oracles -- `pf002` and `pfi001` reach
their own oracles through this same lane, the multi-leaf case included, and so
does this four-leaf golden.

**The engine placements.** `tank_1` and `tank_2` bind `symphony`, `tank_3`
binds `cbc` and `tank_4` binds `highs`. `cbc` solves its binary block and is
proven at a `priceSubproblem` by a lane, while a tank bound to `clp` is refused
by the deep review as `solver.engine_mip_capability_required` and, in a
campaign run without that review, has its block priced by substitution.

**Where the run is pinned:** `tests/fixtures/known_limit_dw_four_leaves/`, a byte
copy of this document whose README states the solver's independent objective and
the verdict expected. It is a fixture and not a matrix lane.

**What this golden teaches.** It is deep-valid, it is codec-valid, its models
follow every authoring convention this pack states, its arithmetic is
independently confirmed, and it finishes at its oracle.

See `promptpack/core/core_protocol.md` section 6.
