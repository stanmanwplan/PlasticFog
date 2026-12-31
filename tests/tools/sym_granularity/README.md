# sym_granularity -- the SYMPHONY granularity driver

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

One program, `pf_SymGranularity` (built under `PF_BUILD_TEST_TOOLS`, so in
`build-tests/`, `build-asan/` and `build-tsan/`; never in `build/`), against the
SYMPHONY the price leaf links.

## What it asks

The price leaf keeps ONE `OsiSymSolverInterface` for its life
(`pf_SubprobService_Solver_Manager.h`, `m_OsiSymph`): loaded from the MPS once
per campaign, its objective zeroed and re-stamped with each round's reduced
costs, and solved through the `symphony` engine the registry creates per solve.
SYMPHONY files its `granularity` parameter (the gcd of the integer objective
coefficients, minus 1e-7) the first time it solves a non-zero objective, and
recomputes it only while the parameter is still at its default 1e-7
(`Master/master.c:1055-1077`); the search then fathoms any node whose bound is
within `granularity` of the incumbent. Does a later round on the same
environment fathom against an earlier round's granularity?

## What it runs

The leaf's own call sequence through the leaf's own seam, so the answer is the
product's and not a model of it: `pf_SolverEngineRegistry::create("symphony")`,
`loadFromArgv()` with the leaf's argv shape (`symphony -F <mps>`), every
coefficient zeroed with `setObjCoeff(i, 0)`, the round's costs stamped, then the
engine's `solveMip()` -- `runSymphony()`'s order.

A covering knapsack over six binaries (weights 13 3 8 11 14 3, demand 23):

| round | costs | what SYMPHONY files |
|---|---|---|
| 1 | 21 27 6 9 6 9 (integer, gcd 3) | granularity 3 - 1e-7 |
| 2 | 17.69 4.91 11.70 16.82 18.16 4.15 (fractional) | the round checked |

* **same**: one environment solves round 1 and then round 2;
* **control**: round 1, then `reset()` and `loadFromArgv()` again (the
  certifier's fresh-container path), then round 2;
* **exact**: round 2's optimum by enumeration of the 64 points.

It also times the two candidate mechanisms for the correction on their own: restoring
the parameter (`setSymParam("granularity", 1e-7)`) against `reset()` plus a
reload of the MPS, each averaged over 200 calls.

## Two modes

By default the driver mirrors the leaf AS BUILT: `runSymphony()` restores the
parameter (`setSymParam("granularity", 1e-7)`) after the re-stamp and before the
solve, and the driver does the same, line for line. `--frozen` omits that line
and mirrors the leaf as it stood before the correction (commit `58f8d52` of the
development repository).

## Reading it

```
cd <scratch> && <repo>/build-tests/pf_SymGranularity | grep -E '^(exact|same|control|cost|SUMMARY)'
```

It writes `sym_granularity.mps` into the working directory (run it from a
scratch directory, never the repository root). Exit 0 when the second solve
equals the control and the enumeration (`verdict=EQUAL`), 1 when it does not
(`verdict=DIFFERS`), 2 on a setup failure.

At that commit: `same round2 status=optimal objective=35 granularity=2.9999999`
at x = 1,0,0,1,0,0 against `control round2 objective=33.54 granularity=1e-07` at
1,0,1,0,0,1 and `exact round2 objective=33.54`: `verdict=DIFFERS`, a column 1.46
worse returned as proven optimal. Costs: `setSymParam` about 0.4 us, `reset()`
plus reload 10-60 us.

With the leaf as built: `same round2 status=optimal objective=33.54
granularity=1e-07` at 1,0,1,0,0,1, equal to the control and the enumeration,
`verdict=EQUAL`, exit 0; `--frozen` still `verdict=DIFFERS` (35).
