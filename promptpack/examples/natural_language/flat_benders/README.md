# STATUS: RUNS TO ITS ORACLE

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

This golden runs end to end through `tests/e2e/run_document.sh` to its oracle.

| | |
|---|---|
| Hand oracle in `problem.metadata` | **17.0** |
| Independent objective, solved monolithically | **17.0** -- CBC 2.10.13 and HiGHS 1.15.1, both Optimal |
| Verdict | the two AGREE |
| What the runtime does | the Benders loop closes: the campaign ends `optimal` at 17.0 in about five seconds |
| Classification | `flat resource` over TWO children, finished |

**The shape.** `flat resource` is a listed, executable row of the pack's shape
menu, and documents of this shape run to their oracles -- `pf004b` reaches 40.0
and the `foreign_aml` golden reaches 18.0 through this same lane, and this golden
reaches 17.0.

**The case it holds.** The master carries ONE epigraph standing for the SUM of
all children's recourse. At round 2 each child's own recourse is within that
epigraph while their sum exceeds it:

    max_k z_k(y)  <=  theta  <  sum_k z_k(y)

A child decides nothing against the epigraph: every child sends its cut, the
master installs the aggregate, and the next round closes the gap. A decision
taken per child against the total would send no cut from either and stop the
loop with the optimum between its own bounds.

**The document is unedited.** No number here is moved to make a run go green.

**Where the run is pinned:** `tests/fixtures/known_limit_benders_aggregate_stall/`,
a byte copy of this document whose README states the solver's independent
objective, the case and the verdict expected. It is a fixture and not a matrix
lane.

**What this golden teaches.** It is deep-valid, it is codec-valid, its models
follow every authoring convention this pack states, its arithmetic is
independently confirmed, and it finishes at its oracle, `optimal` with no gap.

See `promptpack/core/core_protocol.md` section 6.
