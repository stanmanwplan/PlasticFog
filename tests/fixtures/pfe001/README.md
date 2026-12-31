# pfe001 -- the price-directed ENGINE lane

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

The smallest document that can prove a price subproblem ran on a **chosen**
engine. Flat, price-directed, two leaf subproblems, one coupling row; both
children bind `solver.engine: highs`.

```
app --> ovr --> root (RMP service 1038, priceMaster, dip)
                  |                        |
                  v                        v
          A (Sub 10058, highs)     B (Sub 10048, highs)
```

The root stays `dip`. E2 dispatches on `priceSubproblem`,
`resourceSubproblem` and `resourceMaster` and **never** on `priceMaster` --
dip is pinned there, and after E2 the engine/role table refuses any other
engine at that role.

---

## THE ORACLE IS THE HAND-FLATTENED MONOLITH: 6.0

`Pf_e001_mono.zpl` is the union of the root's objective and coupling row with
each child's exactly-one row. Both children are leaves, so nothing has to be
substituted in place of a block.

### The data

| child | option | root cost | shared use |
|---|---|---|---|
| A (10058) | `a1` | 1.0 | 1 |
| A (10058) | `a2` | 4.0 | 0 |
| B (10048) | `b1` | 2.0 | 1 |
| B (10048) | `b2` | 6.0 | 0 |

Capacity `cap = 1`. Each child picks **exactly one** option
(`sub000_001`), and the coupling row is

```
    1*PICK[A,a1] + 0*PICK[A,a2] + 1*PICK[B,b1] + 0*PICK[B,b2]  <=  1
```

### The enumeration, by hand, over all four combinations

| combination | cost | shared use | feasible? |
|---|---|---|---|
| `a1, b1` | 1 + 2 = **3** | 1 + 1 = 2 | **NO** -- 2 > 1 |
| `a1, b2` | 1 + 6 = **7** | 1 + 0 = 1 | yes |
| `a2, b1` | 4 + 2 = **6** | 0 + 1 = 1 | yes |
| `a2, b2` | 4 + 6 = **10** | 0 + 0 = 0 | yes |

Three feasible points, costs 7, 6 and 10. **The minimum is 6.0, attained at
`(a2, b1)`, and it is UNIQUE** -- 6 < 7 < 10 with no tie, so a run that
reports 6.0 reports the one optimal assignment rather than one of several.

### Why this is a decomposition test and not an arithmetic test

Each child's own cheapest option consumes the single unit of capacity: A wants
`a1` (cost 1) and B wants `b1` (cost 2). Solved independently the pair uses 2
units against a capacity of 1, so **independent solves produce an INFEASIBLE
pair.**

The uncoordinated sum of the per-child minima is `1 + 2 = 3`, which is
strictly BETTER than the true optimum of 6.0 and is unreachable. That gap is
the point:

* a run that failed to coordinate cannot land on 6.0 by accident;
* a run that priced nothing distributed cannot either -- and this matters
  here more than usual, because DIP prices an unanswered block locally with
  its internal CBC fallback, so a correct objective is not by
  itself evidence that anything is distributed. The lane therefore asserts
  the per-boundary traffic as EQUALITY as well, exactly as `run_nested.sh`
  does.

### The independent solve -- measured, not asserted

Compiled with the vendored Zimpl and solved with the vendored binaries:

```
$ zimpl -t mps -o Pf_e001_mono Pf_e001_mono.zpl
Name: Pf_e001_mono.zpl   Variables: 4   Constraints: 3   Non Zeros: 6

$ $COIN_OR_INSTALL_DIR/bin/symphony -F Pf_e001_mono.mps
* Optimal Solution Found *
Solution Cost: 6.0000000000
PICK$1@1   1.0000000000        <- PICK$10058$a2   (per Pf_e001_mono.tbl)
PICK$1@2   1.0000000000        <- PICK$10048$b1

$ $COIN_OR_INSTALL_DIR/bin/cbc Pf_e001_mono.mps solve solution /dev/stdout
Result - Optimal solution found
Objective value:                6.00000000
```

Two independent solvers, the same 6.0, and the reported assignment is exactly
the `(a2, b1)` the hand enumeration above picks out. The `.tbl` is what maps
Zimpl's abbreviated column names back to the full names, and it is included so
the mapping above can be checked rather than trusted.

---

## Files

| file | what it is |
|---|---|
| `Pf_e001.zpl` | the root master; installed as `Pf.zpl` by the harness |
| `Sub_01.zpl` | the per-child block rows, included by the root |
| `Pf_e001_mono.zpl` | **the oracle** -- hand-flattened, never distributed |
| `Pf_e001_mono.mps` / `.tbl` | the compiled oracle, kept so the solve above is reproducible |
| `Pf_e001.problem.json` | the definition, binding both children to `highs` |
| `choices.data`, `rmp.data`, `subprobs.data` | the instance data |

`relaxed/Pf_e001.zpl` and `relaxed/Sub_01.zpl` are the LP relaxation of the
two models: the output of `stage_relaxed_pfe001`'s transform in
`tests/e2e/run_engines.sh` over the originals (`binary` becomes
`real >= 0 <= 1` inside a `var` statement; `Sub_01.zpl` declares no variable
and is the original byte for byte). The `pfe-cuopt-stub` and
`pfe-cuopt-refusal` lanes stage them, with the three `.data` files above, for
`Pf_ecuopt_legal.problem.json`, so the cuopt blocks that document binds are
continuous. The originals stay the MIP fixture: every other lane stages them,
and `cuopt-smoke` and `cuopt-roles-smoke` relax their own copies at run time.

Run it with:

```
tests/e2e/run_engines.sh --lane pfe001 --domain 260 --inforepo-port 12360
```
